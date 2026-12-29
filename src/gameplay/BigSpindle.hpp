#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "gameplay/Turf.hpp" // the shared circle's geometry and the four launchers

// One Big Spindle (spindle plus, docs/RULES.md): co-op against one boss circle, shared lives,
// three phases. Uses its own state; Match, replays and the determinism gate are untouched.
namespace spindle::gameplay::big {

inline constexpr int kStations = turf::kStations;
inline constexpr int kPhases = 3;
// Uncalibrated: tune by feel.
inline constexpr std::array<int, kPhases> kGoals{18, 24, 30}; // needles to clear each phase
inline constexpr int kLives = 5;
inline constexpr std::uint64_t kBreakTicks = 3 * 240;   // before each phase
inline constexpr std::uint64_t kPhaseTicks = 60 * 240;

enum class Result { Playing, Won, Lost };

struct Needle {
    double angle = 0.0; // relative to the rotor
    int owner = 0;
    std::uint64_t stuckAt = 0;
};

class BigMatch {
public:
    // humans: bit s set = station s is a person; the others are CPUs.
    BigMatch(unsigned humans, std::uint64_t seed);
    void tick(unsigned presses);

    std::uint64_t now() const { return tick_; }
    Result result() const { return result_; }
    bool over() const { return result_ != Result::Playing; }
    bool onBreak() const { return tick_ < phaseStart_; }
    std::uint64_t breakTicksLeft() const { return onBreak() ? phaseStart_ - tick_ : 0; }
    std::uint64_t ticksLeft() const;
    int phase() const { return phase_; } // 0-based
    int lives() const { return lives_; }
    int remaining() const { return kGoals[static_cast<std::size_t>(phase_)] - static_cast<int>(needles_.size()); }
    const RotorState& rotor() const { return rotor_.state(); }
    const turf::Station& station(int s) const { return stations_[static_cast<std::size_t>(s)]; }
    const std::vector<Needle>& needles() const { return needles_; }

private:
    void crash(int s);
    bool wantsToFire(int s) const;

    Rotor rotor_;
    std::array<turf::Station, kStations> stations_{};
    std::vector<Needle> needles_;
    std::uint64_t tick_ = 0;
    std::uint64_t phaseStart_ = kBreakTicks;
    std::uint64_t random_ = 0;
    int phase_ = 0;
    int lives_ = kLives;
    Result result_ = Result::Playing;
};

} // namespace spindle::gameplay::big
