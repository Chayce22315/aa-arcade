#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string_view>

#include "net/Protocol.hpp"

// The connection monitor (docs/ONLINE.md "The connection monitor"): what the online client says about
// the room, sampled into short histories, and one overall grade. Pure: the app feeds it every tick
// and draws what it keeps.
namespace spindle::net {

enum class LinkQuality { Unknown, Good, Fair, Poor };
std::string_view qualityName(LinkQuality q); // "?", "good", "fair", "poor"

// The grades' limits. Uncalibrated: the pings follow the lobby's ping bars, the rest are guesses.
inline constexpr std::uint32_t kGoodPingMs = 90;
inline constexpr std::uint32_t kFairPingMs = 180;
inline constexpr double kGoodJitterMs = 20.0;           // the spread of a peer's recent pings
inline constexpr double kFairJitterMs = 50.0;
inline constexpr double kGoodRollbacksPerSecond = 4.0;
inline constexpr double kFairRollbacksPerSecond = 12.0;
inline constexpr std::uint64_t kQuietRelayUs = 2'500'000; // the relay pings back every second: this quiet, it is lost

struct QualityInputs {
    std::optional<std::uint32_t> worstPingMs; // the slowest peer (or the relay when alone)
    double worstJitterMs = 0.0;
    double rollbacksPerSecond = 0.0;
    bool relayConnected = true;
};
// The worst of the grades; Unknown while no ping is known yet (and the relay answers).
LinkQuality classifyQuality(const QualityInputs& in);

// The spread (max - min) of the known pings in a history, in ms; 0 with fewer than two.
double pingSpread(const std::deque<std::optional<std::uint32_t>>& history);

struct MonitorSample {
    std::array<bool, kMaxPeers> present{};                       // a device at this relay slot (not this one)
    std::array<std::optional<std::uint32_t>, kMaxPeers> pingMs{}; // its round trip, when known
    std::optional<std::uint32_t> relayPingMs;
    bool relayConnected = true;
    bool inMatch = false;
    // The match's totals so far (RollbackSession::Stats and the client's skipped ticks).
    std::uint64_t rollbacks = 0;
    std::uint64_t deepest = 0;
    std::uint64_t skipped = 0;
    std::uint64_t stalls = 0;
};

class NetMonitor {
public:
    static constexpr std::size_t kHistory = 40;               // ping samples kept per peer: 10 s
    static constexpr std::uint64_t kSampleUs = 250'000;       // a sample every quarter second
    static constexpr std::uint64_t kRateWindowUs = 3'000'000; // rollbacks per second over this long

    void reset();
    // Every tick (or less often): keeps a sample every kSampleUs.
    void sample(std::uint64_t nowUs, const MonitorSample& s);

    const MonitorSample& latest() const { return latest_; }
    const std::deque<std::optional<std::uint32_t>>& history(int slot) const { return history_[static_cast<std::size_t>(slot)]; }
    const std::deque<std::optional<std::uint32_t>>& relayHistory() const { return relayHistory_; }
    double rollbacksPerSecond() const;
    LinkQuality quality() const;
    int samples() const { return samples_; }

private:
    MonitorSample latest_;
    std::array<std::deque<std::optional<std::uint32_t>>, kMaxPeers> history_{};
    std::deque<std::optional<std::uint32_t>> relayHistory_;
    std::deque<std::pair<std::uint64_t, std::uint64_t>> rollbackTimes_; // (µs, total rollbacks)
    std::optional<std::uint64_t> lastSampleUs_;
    int samples_ = 0;
};

} // namespace spindle::net
