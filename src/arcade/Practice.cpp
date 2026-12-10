#include "arcade/Practice.hpp"

#include <algorithm>
#include <format>

#include "gameplay/Powerups.hpp"

namespace spindle::arcade {

namespace {

int lastRound(PracticeSource source, int stages) {
    switch (source) {
    case PracticeSource::Round: return kPracticeMaxRound;
    case PracticeSource::Boss: return kPracticeMaxRound / gameplay::kBossEvery * gameplay::kBossEvery;
    case PracticeSource::Pack: return std::max(1, stages);
    }
    return 1;
}

} // namespace

PracticeSetup normalized(PracticeSetup s, int stages) {
    const int last = lastRound(s.source, stages);
    if (s.source == PracticeSource::Boss) {
        const int boss = (std::max(s.round, 1) + gameplay::kBossEvery - 1) / gameplay::kBossEvery; // up to the next boss
        s.round = std::clamp(boss * gameplay::kBossEvery, gameplay::kBossEvery, last);
    } else {
        s.round = std::clamp(s.round, 1, last);
    }
    s.speedPercent = std::clamp(s.speedPercent, kPracticeMinSpeed, kPracticeMaxSpeed);
    s.rings = std::clamp(s.rings, -1, static_cast<int>(gameplay::kAllPowerups.size()));
    return s;
}

int practiceRound(const PracticeSetup& s, int delta, int stages) {
    PracticeSetup n = normalized(s, stages);
    n.round += delta * (n.source == PracticeSource::Boss ? gameplay::kBossEvery : 1);
    const int last = lastRound(n.source, stages);
    const int first = n.source == PracticeSource::Boss ? gameplay::kBossEvery : 1;
    return std::clamp(n.round, first, last);
}

gameplay::ModeId practiceMode(const PracticeSetup& s) {
    return s.source == PracticeSource::Pack ? gameplay::ModeId::Gauntlet : gameplay::ModeId::Battle;
}

gameplay::MatchConfig practiceConfig(const PracticeSetup& in, gameplay::MatchConfig c, int stages) {
    const PracticeSetup s = normalized(in, stages);
    c.mode = gameplay::modeRules(practiceMode(s));
    c.startRound = s.round;
    c.rotationScale *= s.speedPercent / 100.0;
    c.readyDelay = std::min(c.readyDelay, kPracticeReadyDelay);
    if (s.rings < 0)
        c.powerups.clear();
    else if (s.rings > 0)
        c.powerups = {gameplay::kAllPowerups[static_cast<std::size_t>(s.rings - 1)]};
    if (s.style == PracticeStyle::Drill) {
        // One round, one try: the arcade starts the next attempt when it is over.
        c.mode.end = gameplay::MatchEnd::Stages;
        c.mode.target = 1;
        c.tries = 1;
        c.tally = gameplay::scoring::TallyStyle::Off;
    } else {
        c.tries = kPracticeRunTries;
        if (s.source == PracticeSource::Pack) c.mode.target = std::max(1, stages) - s.round + 1; // the rest of the pack
    }
    return c;
}

std::string practiceSourceName(PracticeSource s) {
    switch (s) {
    case PracticeSource::Round: return "any round";
    case PracticeSource::Boss: return "boss rounds";
    case PracticeSource::Pack: return "a level pack";
    }
    return "any round";
}

std::string practiceStyleName(PracticeStyle s) { return s == PracticeStyle::Drill ? "drill (endless)" : "run (3 tries)"; }

std::string practiceRingsName(int rings) {
    if (rings < 0) return "none";
    if (rings == 0) return "as in the game";
    if (rings > static_cast<int>(gameplay::kAllPowerups.size())) return "none";
    return std::format("{} only", gameplay::powerupName(gameplay::kAllPowerups[static_cast<std::size_t>(rings - 1)]));
}

std::string practiceRoundName(const PracticeSetup& s) {
    switch (s.source) {
    case PracticeSource::Round: return std::format("round {}", s.round);
    case PracticeSource::Boss: return std::format("boss {} (round {})", s.round / gameplay::kBossEvery, s.round);
    case PracticeSource::Pack: return std::format("stage {}", s.round);
    }
    return std::format("round {}", s.round);
}

void PracticeStats::cleared(double seconds) {
    ++clears;
    ++streak;
    bestStreak = std::max(bestStreak, streak);
    lastClear = seconds;
    if (seconds > 0.0 && (bestClear <= 0.0 || seconds < bestClear)) bestClear = seconds;
}

void PracticeStats::missed() {
    ++misses;
    streak = 0;
}

int PracticeStats::clearRate() const {
    const int done = clears + misses;
    return done > 0 ? clears * 100 / done : 0;
}

} // namespace spindle::arcade
