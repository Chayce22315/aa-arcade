#include "arcade/Boards.hpp"

#include <algorithm>
#include <bit>
#include <format>
#include <limits>
#include <string_view>

#include "arcade/Events.hpp"
#include "gameplay/StyleMeter.hpp"

namespace spindle::arcade {
namespace {

std::string count(std::uint64_t n) {
    constexpr auto kMost = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    return groupedNumber(static_cast<std::int64_t>(std::min(n, kMost)));
}

BoardLine line(std::string label, std::string value, std::string note = {}) { return {std::move(label), std::move(value), std::move(note), false}; }

// A date, or a faint "not yet" when there is none.
BoardLine dateLine(std::string label, const std::string& date) {
    if (date.empty()) return {std::move(label), "not yet", {}, true};
    return line(std::move(label), date);
}

std::string holderNote(const RecordEntry& e) {
    std::string note = e.name;
    if (!e.date.empty()) note += (note.empty() ? "" : "  ") + e.date;
    return note;
}

} // namespace

std::optional<gameplay::ModeId> mostPlayedMode(const LifetimeStats& s) {
    std::optional<gameplay::ModeId> best;
    std::uint64_t most = 0;
    for (gameplay::ModeId m : gameplay::kEveryMode) {
        const std::uint64_t n = s.modeMatches[gameplay::modeIndex(m)];
        if (n > most) {
            most = n;
            best = m;
        }
    }
    return best;
}

std::optional<gameplay::PowerupKind> mostTakenRing(const LifetimeStats& s) {
    std::optional<gameplay::PowerupKind> best;
    std::uint64_t most = 0;
    for (std::size_t i = 0; i < s.ringsByKind.size(); ++i)
        if (s.ringsByKind[i] > most) {
            most = s.ringsByKind[i];
            best = static_cast<gameplay::PowerupKind>(i);
        }
    return best;
}

int modesFinishedCount(const LifetimeStats& s) {
    const std::uint32_t every = (1u << gameplay::kModeIdCount) - 1u;
    return std::popcount(s.modesFinished & every);
}

std::string durationText(std::uint64_t seconds) {
    if (seconds < 60) return std::format("{} s", seconds);
    const std::uint64_t minutes = seconds / 60;
    if (minutes < 60) return std::format("{} min", minutes);
    return std::format("{} h {:02} min", minutes / 60, minutes % 60);
}

std::string rankText(int rank) {
    if (rank < 0 || rank >= gameplay::style::kRankCount) return "-";
    return std::string(gameplay::style::rankLetter(static_cast<gameplay::style::Rank>(rank)));
}

BoardPage recordsPage(const Records& r, gameplay::ModeId mode) {
    BoardPage page;
    page.title = std::string(gameplay::modeName(mode));
    page.icon = mode;
    bool any = false;
    for (RecordKind k : kAllRecordKinds) {
        const RecordEntry& e = r.get(mode, k);
        if (e.set) {
            any = true;
            page.lines.push_back(line(std::string(recordName(k)), recordValueText(k, e.value), holderNote(e)));
        } else {
            page.lines.push_back({std::string(recordName(k)), "none yet", {}, true});
        }
    }
    page.subtitle = any ? std::format("the cabinet's best in {}", gameplay::modeName(mode))
                        : std::format("no records yet - a game of {} sets them", gameplay::modeName(mode));
    return page;
}

std::vector<BoardPage> recordsPages(const Records& r) {
    std::vector<BoardPage> pages;
    for (gameplay::ModeId m : gameplay::kEveryMode) pages.push_back(recordsPage(r, m));
    return pages;
}

std::vector<BoardPage> statisticsBoard(const Progress& p) {
    const LifetimeStats& s = p.stats();
    std::vector<BoardPage> pages;

    BoardPage cabinet;
    cabinet.title = "the cabinet";
    cabinet.subtitle = s.firstMatchDate.empty() ? std::string("every game a human played here") : std::format("every game a human played here since {}", s.firstMatchDate);
    cabinet.lines = {
        line("games played", count(s.matches)),
        line("time played", durationText(s.playSeconds)),
        line("longest game", durationText(s.longestMatchSeconds)),
        line("rounds cleared", count(s.roundsCleared)),
        line("needles placed", count(s.needles)),
        line("needles fired", count(s.needlesFired)),
        line("knocked out", count(s.knockouts)),
        line("close calls", count(s.closeCalls)),
        line("times on fire", count(s.fires)),
        line("crowns taken", count(s.crowns)),
    };
    pages.push_back(std::move(cabinet));

    BoardPage best;
    best.title = "the best";
    best.subtitle = "the highest any human reached on this cabinet";
    best.lines = {
        line("best score", groupedNumber(s.bestScore)),
        line("best round", std::to_string(s.bestRound)),
        line("longest combo", std::to_string(s.bestCombo)),
        line("best style rank", s.matches > 0 ? rankText(s.bestRank) : std::string("-")),
        line("SPINDLE ranks", count(s.spindles)),
        line("flawless wins", count(s.flawlessWins)),
        line("initials on the boards", count(s.highScores)),
        dateLine("first game", s.firstMatchDate),
        dateLine("first SPINDLE", s.firstSpindleDate),
    };
    pages.push_back(std::move(best));

    BoardPage modes;
    modes.title = "the modes";
    const int finished = modesFinishedCount(s);
    if (const auto top = mostPlayedMode(s))
        modes.subtitle = std::format("most played: {} - {} of {} modes finished", gameplay::modeName(*top), finished, gameplay::kModeIdCount);
    else
        modes.subtitle = std::format("no games yet - {} of {} modes finished", finished, gameplay::kModeIdCount);
    for (gameplay::ModeId m : gameplay::kEveryMode) {
        const std::uint64_t n = s.modeMatches[gameplay::modeIndex(m)];
        const bool done = (s.modesFinished >> gameplay::modeIndex(m)) & 1u;
        modes.lines.push_back({std::string(gameplay::modeName(m)), count(n), done ? std::string("finished") : std::string(), n == 0});
    }
    modes.icon = mostPlayedMode(s);
    pages.push_back(std::move(modes));

    BoardPage rings;
    rings.title = "the rings";
    if (const auto top = mostTakenRing(s))
        rings.subtitle = std::format("{} rings taken - most often {}", count(s.rings), gameplay::powerupName(*top));
    else
        rings.subtitle = "no rings taken yet";
    for (std::size_t i = 0; i < s.ringsByKind.size(); ++i)
        rings.lines.push_back({std::string(gameplay::powerupName(static_cast<gameplay::PowerupKind>(i))), count(s.ringsByKind[i]), {}, s.ringsByKind[i] == 0});
    pages.push_back(std::move(rings));

    BoardPage medals;
    medals.title = "the medals";
    medals.subtitle = std::format("{} of {} achievements earned", p.earnedCount(), kAchievementCount);
    medals.lines = {
        line("bronze or better", std::to_string(p.medalCount(Tier::Bronze))),
        line("silver or better", std::to_string(p.medalCount(Tier::Silver))),
        line("gold or better", std::to_string(p.medalCount(Tier::Gold))),
        line("platinum", std::to_string(p.medalCount(Tier::Platinum))),
        line("online games", count(s.onlineMatches)),
        line("christmas games", count(s.christmasMatches)),
        line("presents opened", count(p.presentsOpened())),
        line("advent doors cleared", std::format("{} of {}", p.doorsCleared(), christmas::kDoors)),
        line("boss rushes cleared", count(s.bossRushClears)),
        line("credits watched", count(s.creditsWatched)),
    };
    pages.push_back(std::move(medals));
    return pages;
}

SpindleStory spindleStory(const Progress& p, const Records& r) {
    const LifetimeStats& s = p.stats();
    SpindleStory story;
    story.matches = s.matches;
    story.needles = s.needles;
    story.playSeconds = s.playSeconds;
    story.favouriteMode = mostPlayedMode(s);
    if (story.favouriteMode) story.favouriteMatches = s.modeMatches[gameplay::modeIndex(*story.favouriteMode)];
    story.bestRank = s.bestRank;
    story.bestCombo = s.bestCombo;
    story.bestScore = s.bestScore;
    story.medals = p.medalCount(Tier::Bronze);
    story.silver = p.medalCount(Tier::Silver);
    story.gold = p.medalCount(Tier::Gold);
    story.platinum = p.medalCount(Tier::Platinum);
    for (gameplay::ModeId m : gameplay::kEveryMode)
        for (RecordKind k : kAllRecordKinds)
            if (r.get(m, k).set) ++story.recordsHeld;
    story.since = s.firstMatchDate;
    return story;
}

BoardPage storyPage(const SpindleStory& s) {
    BoardPage page;
    page.title = "your spindle story";
    page.subtitle = s.since.empty() ? std::string("this cabinet's time with spindle") : std::format("this cabinet's time with spindle, since {}", s.since);
    page.lines = {
        line("games played", count(s.matches)),
        line("needles placed", count(s.needles)),
        line("time played", durationText(s.playSeconds)),
        s.favouriteMode ? line("favourite mode", std::string(gameplay::modeName(*s.favouriteMode)), std::format("{} games", count(s.favouriteMatches)))
                        : BoardLine{"favourite mode", "not yet", {}, true},
        line("best style rank", s.matches > 0 ? rankText(s.bestRank) : std::string("-")),
        line("longest combo", std::to_string(s.bestCombo)),
        line("best score", groupedNumber(s.bestScore)),
        line("medals", std::format("{} of {}", s.medals, kAchievementCount),
             std::format("{} silver, {} gold, {} platinum", s.silver, s.gold, s.platinum)),
        line("records standing", std::to_string(s.recordsHeld)),
    };
    page.icon = s.favouriteMode;
    return page;
}

} // namespace spindle::arcade
