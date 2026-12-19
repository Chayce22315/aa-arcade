#include "engine/GameServicesIds.hpp"

#include <algorithm>

#include "arcade/ArcadeMachine.hpp"

namespace spindle::platform {

std::string achievementId(std::string_view key) {
    std::string id(kAchievementIdPrefix);
    id += key;
    return id;
}

std::string achievementId(arcade::Achievement a) { return achievementId(arcade::achievementInfo(a).key); }

std::string leaderboardId(gameplay::ModeId mode) {
    std::string id(kLeaderboardIdPrefix);
    id += gameplay::modeKey(mode);
    return id;
}

bool validServiceId(std::string_view id) {
    if (id.empty() || id.size() > kMaxServiceIdLength) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_';
    });
}

std::optional<ScoreSubmission> scoreSubmission(const arcade::MatchResult& result) {
    if (!gameplay::isVoteMode(result.gameMode)) return std::nullopt; // the 1.3 extras have no leaderboards
    int human = -1;
    for (int s = 0; s < gameplay::kMaxStations; ++s) {
        if (result.lineup.seats[static_cast<std::size_t>(s)] != players::SeatKind::Human) continue;
        if (human >= 0) return std::nullopt; // a second human: nobody to credit
        human = s;
    }
    if (human < 0) return std::nullopt;
    return ScoreSubmission{leaderboardId(result.gameMode), result.scores[static_cast<std::size_t>(human)], human};
}

std::vector<arcade::Achievement> AchievementSync::take(const arcade::Progress& progress) {
    std::vector<arcade::Achievement> out;
    for (std::size_t i = 0; i < arcade::kGameCenterAchievementCount; ++i) {
        const auto a = static_cast<arcade::Achievement>(i);
        if (reported_[i] || !progress.earned(a)) continue;
        reported_[i] = true;
        out.push_back(a);
    }
    return out;
}

} // namespace spindle::platform
