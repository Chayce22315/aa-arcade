#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"
#include "net/Lobby.hpp"
#include "net/Protocol.hpp"
#include "net/ReliableChannel.hpp"
#include "net/RollbackSession.hpp"
#include "net/Transport.hpp"
#include "scripting/LuaSandbox.hpp"

// One device's online play: the room on the relay (host or join by code), the lobby over reliable
// channels (guests talk to the host only), and the match: input sent to every other device through
// the relay 60 times a second (20 over a WebSocket relay), a RollbackSession, time sync, and the host's drops. No UI and no SDL;
// the game calls update() every frame and stepMatch() every simulation tick. docs/ONLINE.md.
namespace spindle::net {

inline constexpr std::uint64_t kHandshakeRetryUs = 500'000;
inline constexpr std::uint64_t kHandshakeTimeoutUs = 5'000'000;
inline constexpr std::uint64_t kRelayPingUs = 1'000'000;
inline constexpr std::uint64_t kRelaySilenceUs = 10'000'000; // no PONG for this long: the relay is gone
inline constexpr std::uint64_t kInputSendUs = 16'667;        // input packets at 60 Hz
// Over a WebSocket relay every message is billed and TCP already resends what is lost: 20 Hz.
inline constexpr std::uint64_t kWebSocketInputSendUs = 50'000;
inline constexpr std::uint64_t kDropSeconds = 10;            // the host drops a device silent this long in a match
inline constexpr std::uint64_t kDropUs = kDropSeconds * 1'000'000;
inline constexpr std::uint64_t kHostSilenceUs = kDropUs + 5'000'000; // a guest gives up on a silent host
inline constexpr std::uint64_t kLobbyPingUs = 1'000'000;
inline constexpr std::uint64_t kLingerUs = 5'000'000; // after the end, keep sending input until everyone has it
inline constexpr int kSyncSkipEvery = 60;             // a device ahead of the others skips one tick in 60
inline constexpr double kSyncSlackTicks = 3.0;        // ... when more than this far ahead (uncalibrated)

// Watching a room (docs/ONLINE.md "Watching a room"): a device in the room with no seat. The host sends
// it every station's input; it plays the match only where all of that input is known, a little behind.
inline constexpr std::uint64_t kWatchAnswerUs = 5'000'000; // no answer to a Watch this long: the host can't take watchers
inline constexpr std::uint64_t kWatchDelayTicks = 60;      // a watcher starts (and restarts) this far behind its input: 250 ms
inline constexpr std::uint64_t kWatchCatchUpTicks = 480;   // more than 2 s behind: it catches up, quietly
inline constexpr int kWatchMaxStepsPerTick = 16;           // match ticks per simulation tick while catching up
// How many match ticks a watcher plays this simulation tick, given the input it has (`frontier`: every
// station's input is known below it). `buffering` holds back until kWatchDelayTicks are in hand, and
// comes back whenever the input runs dry. Uncalibrated.
int watchSteps(std::uint64_t tick, std::uint64_t frontier, bool& buffering);

struct ClientConfig {
    Endpoint relay;
    std::string build; // the replay build id: devices with different builds cannot play together
    std::string name;
    StateHasher hasher = &gameplay::stateHash; // null: no desync check
    std::uint64_t seed = 1; // request nonces
    std::uint64_t inputSendUs = kInputSendUs; // how often match input goes out
};

enum class ClientState {
    Idle,
    Connecting, // waiting for the relay to make or open the room
    Lobby,
    Starting,   // guest: the host started a match, acceptStart() builds it
    InMatch,
    Closed
};

enum class CloseReason {
    None,
    Left,
    RelayUnreachable,
    NoSuchRoom,
    RoomFull,
    RateLimited,
    ServerFull,
    BadVersion,
    BuildMismatch,
    MatchRunning,
    HostLeft,
    RoomExpired,
    RelayShutdown,
    HostSilent,
    Dropped,      // the host dropped this device from the match
    ProtocolError
};

enum class ClientEventType {
    RoomReady,     // the room exists / was joined: code() and isHost() are valid
    RosterChanged,
    StartReceived, // guest: call acceptStart()
    MatchStarted,
    EmoteReceived, // station, emote
    StationDropped,// station
    Desynced,
    BackInLobby,
    Closed         // closeReason()
};

struct ClientEvent {
    ClientEventType type = ClientEventType::RosterChanged;
    int station = -1;
    Emote emote = Emote::Hello;
};

// What the host picks; the line-up comes from the roster.
struct MatchSpec {
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    gameplay::MatchConfig config;
    std::string pack; // the level pack text when not the built-in levels
};

enum class StepResult {
    Advanced,
    Stalled,  // waiting for another device's input
    Skipped,  // time sync: this device is ahead
    Over,     // the match ended and every device's input up to the end is in
    Desynced, // out of sync with the host: the match is over on this device
    NotPlaying
};

class OnlineClient {
public:
    OnlineClient(Transport& transport, ClientConfig config);
    ~OnlineClient();
    OnlineClient(const OnlineClient&) = delete;
    OnlineClient& operator=(const OnlineClient&) = delete;

    void host(std::uint64_t nowUs);
    void join(const std::string& code, std::uint64_t nowUs);
    // Joins a room to watch: no seat, no votes, no input (a match under way is followed from its start).
    void watch(const std::string& code, std::uint64_t nowUs);
    void leave();
    // Network in and out, timers: call every frame.
    void update(std::uint64_t nowUs);

    ClientState state() const { return state_; }
    CloseReason closeReason() const { return closeReason_; }
    const std::string& code() const { return code_; }
    bool isHost() const { return slot_ >= 0 && slot_ == hostSlot_; }
    bool watching() const { return watching_; }
    bool watchAccepted() const { return watchAccepted_; } // the host took this device as a watcher
    // A watcher more than kWatchCatchUpTicks behind the input it has (it joined mid-match, or stalled).
    bool catchingUp() const;
    std::optional<int> localStation() const { return localStation_; }
    const Roster& roster() const { return roster_; }
    // Round-trip time to the device playing a station, if known.
    std::optional<std::uint32_t> pingMs(int station) const;
    // ---- the connection monitor (docs/ONLINE.md "The connection monitor")
    int slot() const { return slot_; }
    int hostSlot() const { return hostSlot_; }
    bool peerPresent(int slot) const { return slot >= 0 && slot < kMaxPeers && slot != slot_ && peers_[static_cast<std::size_t>(slot)].present; }
    std::optional<std::uint32_t> peerPingMs(int slot) const;
    std::optional<std::uint32_t> relayPingMs() const { return relayRttMs_; }
    std::uint64_t relayQuietUs() const { return nowUs_ > relayHeardUs_ ? nowUs_ - relayHeardUs_ : 0; } // since the relay last spoke
    std::vector<ClientEvent> takeEvents();

    // ---- lobby
    bool setCpuSeat(int station, bool on, std::uint8_t level = 0); // host only
    void setReady(bool ready);
    void setName(const std::string& name);
    void vote(int mode); // a gameplay::ModeId, -1 to clear
    void emote(Emote e);

    // ---- match
    // Host: starts a match with the roster's line-up. False when there are fewer than two players.
    bool startMatch(const MatchSpec& spec, gameplay::LevelProvider& levels);
    // Guest, after StartReceived: the setup (and the host's pack text, if any) to build levels for.
    const std::optional<MatchSetup>& pendingStart() const { return pendingStart_; }
    const std::string& pendingPack() const { return pendingPack_; }
    bool acceptStart(gameplay::LevelProvider& levels);
    // One simulation tick. presses[s] counts only for this device's stations; presses made while the
    // match waits are kept for the next tick that runs.
    StepResult stepMatch(const std::array<int, gameplay::kMaxStations>& presses);
    RollbackSession* session() { return session_.get(); }
    const RollbackSession* session() const { return session_.get(); }
    // Host: back to the line-up after the results (guests follow).
    void returnToLobby();
    std::uint64_t skippedTicks() const { return skipped_; }

private:
    struct PeerState {
        bool present = false;
        bool watching = false;  // host: this device watches (it gets every station's input from the host)
        bool startSent = false; // host: it has this match's Start
        std::size_t dropsSent = 0; // host: how many of this match's drops it has been told about
        std::unique_ptr<ReliableChannel> channel; // host: to each guest; guest: to the host only
        std::uint32_t lastStamp = 0;               // the last stamp heard from it
        std::uint64_t stampHeardUs = 0;
        std::optional<std::uint32_t> rttMs;
        std::uint64_t lastHeardUs = 0;            // its last input packet (match)
        std::uint32_t tick = 0;                   // the tick it reported then
        std::array<std::uint32_t, kWireStations> acks{}; // how much of each station's input it has
        bool inMatch = false;
        bool dropped = false;
    };

    void sendRelay(const RelayPacket& p);
    void sendPeer(std::uint8_t toMask, const PeerPacket& p);
    void sendLobby(int slot, const LobbyMessage& m);
    void broadcastLobby(const LobbyMessage& m, bool watchers = true);
    void broadcastRoster();
    void close(CloseReason why);
    void event(ClientEventType type, int station = -1, Emote e = Emote::Hello);
    void onRelay(const RelayPacket& p);
    void onPeers(std::uint8_t peers, std::uint8_t host);
    void onPeerPacket(int from, const PeerPacket& p);
    void onLobby(int from, const LobbyMessage& m);
    void onInputs(int from, const InputsPacket& in);
    void hostSeatGuest(int from, const LobbyMessage& hello);
    void freeSeatsOf(int slot);
    void beginMatch(const StartInfo& start, const MatchSetup& setup, gameplay::LevelProvider& levels);
    bool sendInputs();        // true when every player has all of this device's input
    bool sendWatcherInputs(); // host: true when every watcher has all of the input
    void sendWatcherDrops();  // host: drops a watcher can follow now (it has the input up to them)
    void hostWatch(int from, const LobbyMessage& m);
    void hostDrops();
    void dropSlot(int slot);
    bool aheadOfOthers() const;
    PeerState& peer(int slot) { return peers_[static_cast<std::size_t>(slot)]; }
    std::uint32_t nowMs() const { return static_cast<std::uint32_t>(nowUs_ / 1000); }
    std::uint8_t matchMask() const;

    Transport& transport_;
    ClientConfig config_;
    scripting::Pcg32 rng_;
    ClientState state_ = ClientState::Idle;
    CloseReason closeReason_ = CloseReason::None;
    std::uint64_t nowUs_ = 0;

    // relay
    bool hosting_ = false;
    bool watching_ = false;      // joined to watch
    bool watchAccepted_ = false; // ... and the host said yes
    std::uint64_t watchAskedUs_ = 0;
    bool watchBuffering_ = true;
    std::optional<std::uint32_t> relayRttMs_;
    std::string code_;
    std::uint32_t nonce_ = 0;
    std::uint64_t token_ = 0;
    int slot_ = -1;
    int hostSlot_ = -1;
    std::uint64_t requestSentUs_ = 0, requestStartUs_ = 0;
    std::uint64_t lastRelayPingUs_ = 0, relayHeardUs_ = 0, lastLobbyPingUs_ = 0;
    std::array<PeerState, kMaxPeers> peers_{};

    // lobby
    Roster roster_;
    std::optional<int> localStation_;
    std::vector<ClientEvent> events_;

    // match
    std::uint16_t epoch_ = 0;
    std::optional<MatchSetup> pendingStart_;
    std::string pendingPack_;
    std::optional<StartInfo> pendingInfo_;
    std::vector<DropInfo> pendingDrops_; // drops that came before acceptStart()
    std::optional<StartInfo> currentStart_; // host: the match under way (a watcher joining late gets it)
    std::vector<DropInfo> drops_;           // host: the match's drops so far (watchers get them late)
    std::array<std::uint8_t, kWireStations> owners_{kNoSlot, kNoSlot, kNoSlot, kNoSlot};
    std::unique_ptr<RollbackSession> session_;
    std::array<int, gameplay::kMaxStations> heldPresses_{};
    std::uint64_t lastInputSendUs_ = 0;
    std::uint64_t matchStartUs_ = 0;
    std::uint64_t lingerUntilUs_ = 0;
    bool overReported_ = false;
    bool desyncReported_ = false;
    int syncCount_ = 0;
    std::uint64_t skipped_ = 0;
};

} // namespace spindle::net
