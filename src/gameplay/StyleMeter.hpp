#pragma once

#include <cstdint>
#include <string_view>

// The style meter (docs/RULES.md "Style meter"): every station climbs ranks D to SSS by playing well
// and quickly, and the top rank, SPINDLE, is a short buff. The rank multiplies needle points. Pure and
// deterministic: the match feeds it gains and misses and ticks it only while a round is played, so it
// is frozen over the round end screen and the ready pause (the round-end safe). Values are uncalibrated.
namespace spindle::gameplay::style {

enum class Rank : int { D, C, B, A, S, SS, SSS, Spindle };
inline constexpr int kRankCount = 8;

enum class Gain { Needle, CloseCall, Ring, Burn, Clear, FirstClear };

inline constexpr double kSpindleSeconds = 6.0;
inline constexpr double kDropRefill = 0.7;   // gauge after draining down a rank
inline constexpr double kMissRefill = 0.5;   // gauge after a miss
inline constexpr double kAfterSpindle = 0.3; // SSS gauge when the buff runs out
inline constexpr double kSpindleCooldownSeconds = 15.0; // of play after the buff before SPINDLE can come again

std::string_view rankLetter(Rank r); // "D" ... "SSS", "SPINDLE"
std::string_view rankWord(Rank r);   // "dull" ... "savage", "" for SPINDLE
double rankMultiplier(Rank r);       // needle points: x1.0 at D up to x3.0 at SPINDLE
double gainAmount(Gain g);           // before the per-rank difficulty
double drainPerSecond(Rank r);

class StyleMeter {
public:
    struct Changes {
        int up = 0;
        int down = 0;
        bool spindleStarted = false;
        bool spindleEnded = false;
    };

    // Adds style for something done well; `count` repeats it (burnt needles).
    void gain(Gain g, int count = 1);
    // A miss: down two ranks (a shield bounce: half a miss, one rank). The buff ends on a full miss.
    void miss(bool half);
    // One simulation tick of play: the gauge drains, the buff counts down.
    void tick();

    Rank rank() const { return rank_; }
    double gauge() const { return gauge_; }
    bool spindle() const { return spindleTicks_ > 0; }
    std::uint32_t spindleTicksLeft() const { return spindleTicks_; }
    std::uint32_t cooldownTicksLeft() const { return cooldownTicks_; }
    double multiplier() const { return rankMultiplier(rank_); }
    // The round-end safe: the buff freezes between rounds, but carries over only once. Call when the
    // station's round starts and when it ends.
    void roundStarted() { carried_ = spindle(); }
    void roundEnded();
    void restoreSpindle(std::uint32_t ticksLeft);
    void reset() { *this = StyleMeter{}; }
    Changes take();

private:
    void setRank(Rank r);

    Rank rank_ = Rank::D;
    double gauge_ = 0.0;
    std::uint32_t spindleTicks_ = 0;
    std::uint32_t cooldownTicks_ = 0;
    bool carried_ = false; // the buff was already on when this round started
    Changes pending_;
};

} // namespace spindle::gameplay::style
