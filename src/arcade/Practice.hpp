#pragma once

#include <string>

#include "gameplay/Match.hpp"
#include "gameplay/Modes.hpp"

namespace spindle::arcade {

// Practice mode (docs/RULES.md "Practice"): one player at station 1, any round, nothing recorded (no
// high scores, replays, stats, achievements or bookkeeping).
enum class PracticeSource { Round, Boss, Pack };
// Drill: one round at a time; a miss plays it again, a clear moves on to the next one.
// Run: an ordinary solo game from the chosen round, with kPracticeRunTries tries.
enum class PracticeStyle { Drill, Run };

inline constexpr int kPracticeMaxRound = 99;
inline constexpr int kPracticeRunTries = 3;
// The circle's speed, as a share of the operator's rotation speed (percent).
inline constexpr int kPracticeMinSpeed = 50;
inline constexpr int kPracticeMaxSpeed = 150;
inline constexpr int kPracticeSpeedStep = 10;
// Slow motion: the match moves on one tick in this many cabinet ticks (2 = half speed). Uncalibrated.
inline constexpr int kPracticeSlowEvery = 2;
// The ready pause before each practice attempt (seconds; shorter than a match's so retries are quick).
// Uncalibrated.
inline constexpr double kPracticeReadyDelay = 0.9;

struct PracticeSetup {
    PracticeSource source = PracticeSource::Round;
    PracticeStyle style = PracticeStyle::Drill;
    int round = 1;         // Round: 1..99. Boss: a multiple of kBossEvery. Pack: the stage, 1..stages
    std::string pack;      // Pack: the pack's file name ("starter" = the built-in one)
    int speedPercent = 100;
    int rings = 0;         // -1 = none, 0 = as the game plays them, k = only gameplay::kAllPowerups[k - 1]
    bool aimGuide = true;
    bool slowMotion = false;
    bool operator==(const PracticeSetup&) const = default;
};

// Every field clamped into range: the round onto the source's steps (stages = the pack's stage count).
PracticeSetup normalized(PracticeSetup s, int stages);
// The round `delta` steps away (bosses step by kBossEvery), clamped to the source's range.
int practiceRound(const PracticeSetup& s, int delta, int stages);
// The match one practice attempt plays. base: the operator's match settings (timers, fire meter, rings).
gameplay::MatchConfig practiceConfig(const PracticeSetup& s, gameplay::MatchConfig base, int stages);
// The mode the screens show: gauntlet for a pack, battle otherwise.
gameplay::ModeId practiceMode(const PracticeSetup& s);
std::string practiceSourceName(PracticeSource s);
std::string practiceStyleName(PracticeStyle s);
std::string practiceRingsName(int rings);
// "round 12", "boss 3 (round 30)", "stage 4"
std::string practiceRoundName(const PracticeSetup& s);

// The numbers on the practice panel: for the round being practised, and for the whole session.
struct PracticeStats {
    int attempts = 0;
    int clears = 0;
    int misses = 0;
    int throws = 0;
    int placed = 0;
    int closeCalls = 0;
    int streak = 0;     // clears in a row
    int bestStreak = 0;
    double bestClear = 0.0; // the fastest clear in seconds (0 = none yet)
    double lastClear = 0.0;

    void cleared(double seconds);
    void missed();
    // Clears out of attempts that finished, 0..100 (0 before any).
    int clearRate() const;
    bool operator==(const PracticeStats&) const = default;
};

} // namespace spindle::arcade
