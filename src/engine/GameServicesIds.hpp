#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Progress.hpp"
#include "gameplay/Modes.hpp"

namespace spindle::arcade {
struct MatchResult;
}

// The ids spindle reports to Game Center, and when it reports them (docs/GAME_CENTER.md). The ids are
// made from the keys progress.ini and highscores.ini already use, so a new achievement or mode gets
// one without a table to keep in step; the same ids must exist in App Store Connect. Pure code: the
// tests check it without a device.
namespace spindle::platform {

inline constexpr std::string_view kAchievementIdPrefix = "spindle.ach.";
inline constexpr std::string_view kLeaderboardIdPrefix = "spindle.lb.";
inline constexpr std::size_t kMaxServiceIdLength = 100; // App Store Connect's limit

std::string achievementId(std::string_view key); // "spindle.ach.first_pin"
std::string achievementId(arcade::Achievement a);
std::string leaderboardId(gameplay::ModeId mode); // "spindle.lb.battle"
// Non-empty, at most kMaxServiceIdLength, only ASCII letters, digits, '.' and '_'.
bool validServiceId(std::string_view id);

// A finished match's score for the mode's leaderboard. Only when exactly one human played on this
// device (a phone has one signed-in player, so a shared cabinet game has nobody to credit).
struct ScoreSubmission {
    std::string leaderboard;
    std::int64_t score = 0;
    int station = -1;
};
std::optional<ScoreSubmission> scoreSubmission(const arcade::MatchResult& result);

// Which earned achievements still have to be reported in this sign-in.
class AchievementSync {
public:
    // The achievements earned in `progress` that were not handed out since the last reset; each is
    // handed out once. Only the first kGameCenterAchievementCount: the later ones have no ids.
    std::vector<arcade::Achievement> take(const arcade::Progress& progress);
    // A new sign-in: every earned achievement is handed out again (the service may never have seen
    // them, e.g. earned before the player signed in).
    void reset() { reported_ = {}; }

private:
    std::array<bool, arcade::kGameCenterAchievementCount> reported_{};
};

} // namespace spindle::platform
