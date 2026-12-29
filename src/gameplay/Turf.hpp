#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "gameplay/Rotor.hpp"

// Turf (spindle plus, docs/RULES.md "Turf"): four stations fire at once, from four sides, into one
// shared circle. A needle that sticks claims the arc around it, taking it from whoever held it.
// Uses its own rules and state; Match, replays and the determinism gate are untouched.
namespace spindle::gameplay::turf {

inline constexpr int kStations = 4;
inline constexpr int kSectors = 360;
inline constexpr int kNoOwner = -1;

// Uncalibrated: tune by feel.
inline constexpr double kCoreRadius = 70.0;
inline constexpr double kNeedleLength = 210.0;
inline constexpr double kBallRadius = 10.0;
inline constexpr double kLaunchDistance = 390.0;
inline constexpr double kNeedleSpeed = 1500.0;
inline constexpr int kClaimHalfWidth = 10;          // sectors each side of a stuck needle
inline constexpr std::uint64_t kCountdownTicks = 3 * 240;
inline constexpr std::uint64_t kMatchTicks = 90 * 240;
inline constexpr std::uint64_t kReloadTicks = 72;    // 0.3 s
inline constexpr std::uint64_t kStunTicks = 240;     // after a crash
inline constexpr std::uint64_t kNeedleLife = 8 * 240; // then it drops; its turf stays

// Where each station fires from: P1 left, P2 bottom, P3 top, P4 right (screen radians, y down).
double stationAngle(int station);

struct Needle {
    double angle = 0.0; // relative to the rotor
    int owner = 0;
    std::uint64_t stuckAt = 0;
};

struct Station {
    bool human = false;
    bool flying = false;
    double distance = 0.0;
    std::uint64_t readyAt = 0; // may fire from this tick on
    std::uint64_t crashedAt = 0;
    bool crashed = false;      // has crashed at least once (crashedAt is valid)
    int crashes = 0;
};

struct Claim {
    double angle = 0.0; // relative to the rotor
    int owner = 0;
    int stolen = 0; // sectors taken from rivals
    std::uint64_t tick = 0;
};

class TurfMatch {
public:
    // humans: bit s set = station s is a person; the others are CPUs.
    TurfMatch(unsigned humans, std::uint64_t seed);

    // presses: bit s set = station s pressed fire on this tick (ignored for CPUs).
    void tick(unsigned presses);

    std::uint64_t now() const { return tick_; }
    bool counting() const { return tick_ < kCountdownTicks; }
    bool over() const { return over_; }
    std::uint64_t ticksLeft() const;
    const RotorState& rotor() const { return rotor_.state(); }
    const Station& station(int s) const { return stations_[static_cast<std::size_t>(s)]; }
    const std::vector<Needle>& needles() const { return needles_; }
    const std::vector<Claim>& claims() const { return claims_; } // the last second's, for effects
    int ownerAt(int sector) const { return sectors_[static_cast<std::size_t>(sector)]; }
    int owned(int station) const;
    int claimed() const; // sectors with any owner
    int winner() const;  // kNoOwner while playing or on a tie

private:
    void stick(int s, double rel);
    void crash(int s);
    bool wantsToFire(int s) const;
    int gain(int s, double rel) const;
    std::uint32_t random(std::uint32_t bound);

    Rotor rotor_;
    std::array<Station, kStations> stations_{};
    std::array<int, kSectors> sectors_{};
    std::array<std::uint64_t, kStations> botAt_{}; // a CPU's planned press (0 = none)
    std::vector<Needle> needles_;
    std::vector<Claim> claims_;
    std::uint64_t tick_ = 0;
    std::uint64_t random_ = 0;
    bool over_ = false;
};

} // namespace spindle::gameplay::turf
