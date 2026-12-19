#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

#include "arcade/Replay.hpp"
#include "gameplay/Match.hpp"
#include "gameplay/StateHash.hpp"
#include "net/Lobby.hpp"
#include "net/Protocol.hpp"

// One online match on one device, GGPO style: this device's presses go in at once, the other players'
// presses are predicted as "none" until they arrive, and when a real press turns up for a tick already
// simulated the match is restored from that tick's snapshot and played forward again. docs/ONLINE.md
// "Netcode" walks through it. Every device runs the same deterministic Match on the same inputs, so a
// confirmed tick (every station's input known) is the same on every device; hashes check that.
namespace spindle::net {

inline constexpr int kRollbackTicks = 72;                         // 300 ms of prediction, then the match waits
inline constexpr int kSnapshotRing = 2 * kRollbackTicks + 16;     // a drop may reach back a second window
inline constexpr std::uint32_t kHashIntervalTicks = 240;          // one state hash a second
inline constexpr std::uint64_t kLateEventTicks = 24;              // events found more than 100 ms late are not shown
inline constexpr std::uint64_t kMaxSessionTicks = 240ull * 60 * 60; // an hour, then the match stops

// A fingerprint of the match for the desync check: gameplay::stateHash (gameplay/StateHash.hpp).
using StateHasher = std::uint64_t (*)(const gameplay::Match&);

struct TimedEvent {
    std::uint64_t tick = 0; // the tick that produced it
    gameplay::MatchEvent event;
};

struct SessionSetup {
    gameplay::MatchConfig config;
    std::vector<gameplay::ParticipantSpec> participants;
    std::array<bool, gameplay::kMaxStations> local{}; // the stations whose presses this device makes (its player, the host's CPUs)
    StateHasher hasher = &gameplay::stateHash; // null: no desync check
};

class RollbackSession {
public:
    RollbackSession(const SessionSetup& setup, gameplay::LevelProvider& levels);

    // ---- the clock
    std::uint64_t tick() const { return current_.tickCount(); }
    // Every station's input is known for the ticks below this (never above tick()).
    std::uint64_t confirmedTick() const;
    // The same without the cap at tick(): how far the known input reaches (a watcher plays up to it).
    // ~0 when no station has input to wait for.
    std::uint64_t inputFrontier() const;
    // False while the match is over, out of sync, or too far ahead of the slowest input (a stall).
    bool canAdvance() const;
    // Feeds this device's presses for tick() (other stations' entries are ignored) and simulates it.
    void advance(const std::array<int, gameplay::kMaxStations>& localPresses);

    // ---- input from the other devices
    // A remote station's presses over [start, start + length). What overlaps known input must agree
    // with it: false when it does not (that device is broken or lying). Gaps are ignored.
    bool addInput(const StationInput& in);
    // The host's word that a station leaves at drop.endTick. False when this device cannot follow it
    // (it lacks that station's input before drop.base, it is one of this device's own stations, or the
    // tick is beyond rollback reach): the match is over for this device.
    bool applyDrop(const DropInfo& drop);
    // Rolls back and replays whatever the new input proved wrong (advance() does it first anyway).
    void reconcile();

    // ---- for the network layer
    std::uint32_t knownCount(int station) const;
    // This device's presses for a station from `from`: up to kMaxInputSpan ticks of what is known,
    // cut short so it encodes in at most maxBytes.
    StationInput inputFor(int station, std::uint32_t from, std::size_t maxBytes) const;
    // A station's presses over [from, to) (for a drop message).
    std::vector<DropPress> pressesBetween(int station, std::uint32_t from, std::uint32_t to) const;
    bool isLocal(int station) const { return setup_.local[static_cast<std::size_t>(station)]; }
    bool isPlaying(int station) const { return playing_[static_cast<std::size_t>(station)]; }
    bool dropped(int station) const { return dropAt_[static_cast<std::size_t>(station)] != kNever; }
    int dropCount() const { return dropCount_; }
    // (station, tick) of every drop applied, in order.
    const std::vector<std::pair<int, std::uint64_t>>& drops() const { return dropLog_; }
    // The stations whose input is holding confirmation back.
    std::vector<int> waitingOn() const;

    // ---- desync check (each guest compares its hashes with the host's)
    // The newest hash of a confirmed state at a multiple of kHashIntervalTicks.
    std::optional<std::pair<std::uint32_t, std::uint64_t>> latestHash() const;
    // The host's hash of tick `tick` after `drops` drops. Compared as soon as this device has its own
    // hash of that tick after as many drops; a difference marks the session out of sync.
    void checkHash(std::uint32_t tick, std::uint64_t hash, int drops);
    bool desynced() const { return desynced_; }
    std::uint64_t desyncTick() const { return desyncTick_; }
    // Marks the session out of sync for a reason found outside it (bad input from a peer).
    void markDesynced();

    // ---- results
    const gameplay::Match& match() const { return current_; } // the predicted present: draw this
    // Each event once, as soon as it is simulated (prediction included), unless it turned up too late.
    std::vector<TimedEvent> takePresentationEvents();
    // The final events of confirmed ticks, once each: achievements and stats count these.
    std::vector<TimedEvent> takeConfirmedEvents();
    // The match ended, and every input before its end is known.
    bool confirmedOver() const { return current_.over() && current_.tickCount() <= confirmedTick(); }
    // Every press below the confirmed tick, as a replay records them.
    std::vector<arcade::ReplayPress> confirmedPresses() const;

    struct Stats {
        std::uint64_t rollbacks = 0, resimulated = 0, deepest = 0, stalls = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    static constexpr std::uint64_t kNever = ~0ull;
    struct Frame {
        std::uint64_t tick = 0;
        gameplay::Match state;                         // before this tick
        std::array<std::uint8_t, gameplay::kMaxStations> used{}; // the presses fed into it
        std::uint8_t forfeits = 0;                     // stations forfeited at its start
        std::vector<gameplay::MatchEvent> events;      // what it produced
    };

    int inputAt(int station, std::uint64_t tick) const;
    std::uint64_t effectiveKnown(int station) const;
    std::uint8_t forfeitsAt(std::uint64_t tick) const;
    Frame* frame(std::uint64_t tick);
    const Frame* frame(std::uint64_t tick) const;
    void simulate();                          // one tick from current_, recording its frame
    void present(std::uint64_t tick, const std::vector<gameplay::MatchEvent>& events, std::uint64_t now);
    void confirm();                           // confirmed events and hashes up to the frontier
    void compareHash();

    SessionSetup setup_;
    gameplay::Match current_;
    std::array<bool, gameplay::kMaxStations> playing_{};
    std::array<std::vector<std::uint8_t>, gameplay::kMaxStations> inputs_;
    std::array<std::uint32_t, gameplay::kMaxStations> known_{};
    std::array<std::uint64_t, gameplay::kMaxStations> dropAt_{kNever, kNever, kNever, kNever};
    int dropCount_ = 0;
    std::vector<std::pair<int, std::uint64_t>> dropLog_;
    std::vector<std::optional<Frame>> ring_;
    std::uint64_t dirtyFrom_ = kNever;
    std::uint64_t confirmedEmitted_ = 0;    // confirmed events handed out below this tick
    std::uint64_t nextHashTick_ = 0;        // the next multiple of kHashIntervalTicks to hash
    std::deque<std::tuple<std::uint32_t, std::uint64_t, int>> ownHashes_; // (tick, hash, drops)
    std::optional<std::tuple<std::uint32_t, std::uint64_t, int>> hostHash_;
    bool desynced_ = false;
    std::uint64_t desyncTick_ = 0;
    std::set<std::tuple<std::uint64_t, int, int, int>> presented_; // (tick, type, station, nth alike in that tick)
    std::vector<TimedEvent> presentation_;
    std::vector<TimedEvent> confirmed_;
    Stats stats_{};
};

} // namespace spindle::net
