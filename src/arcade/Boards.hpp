#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "arcade/Progress.hpp"
#include "arcade/Records.hpp"
#include "gameplay/Modes.hpp"
#include "gameplay/Powerups.hpp"

// The pages the extras show about the cabinet (docs/RULES.md "Records", "Statistics", "Your spindle
// story"): built from the saves as plain lines, so the screens only lay them out. Pure code.
namespace spindle::arcade {

// One line of a board: a label, its value, and a small note after it (who and when, a share).
struct BoardLine {
    std::string label;
    std::string value;
    std::string note;
    bool faint = false; // nothing there yet ("none yet"), or locked
    bool operator==(const BoardLine&) const = default;
};

// One page: a title, a line under it, then label / value lines or prose (the archives), or both.
struct BoardPage {
    std::string title;
    std::string subtitle;
    std::vector<BoardLine> lines;
    std::vector<std::string> text;
    std::optional<gameplay::ModeId> icon;
    bool locked = false; // a development note not unlocked yet: its title and hint only
    bool operator==(const BoardPage&) const = default;
};

// A group of pages the screen pages through (the archives: history, the cabinet's firsts, the notes).
struct BoardSection {
    std::string name;
    std::vector<BoardPage> pages;
    bool operator==(const BoardSection&) const = default;
};

// The mode with the most matches and the ring kind taken most often; ties go to the lower index, and
// nullopt when nothing is counted yet.
std::optional<gameplay::ModeId> mostPlayedMode(const LifetimeStats& s);
std::optional<gameplay::PowerupKind> mostTakenRing(const LifetimeStats& s);
// How many of the modes have been finished at least once (LifetimeStats::modesFinished's bits).
int modesFinishedCount(const LifetimeStats& s);
// "2 h 05 min", "45 min", "30 s" (whole seconds in).
std::string durationText(std::uint64_t seconds);
// "SSS", "SPINDLE"; "-" for none (a rank number outside the ranks).
std::string rankText(int rank);

// Records: one page per mode (gameplay::kEveryMode order), a line per record kind.
BoardPage recordsPage(const Records& r, gameplay::ModeId mode);
std::vector<BoardPage> recordsPages(const Records& r);

// The statistics board: every lifetime counter over kStatisticsPages pages.
inline constexpr int kStatisticsPages = 5;
std::vector<BoardPage> statisticsBoard(const Progress& p);
// The attract loop's Stats page shows the "this machine" summary, then this many board pages, each for
// this long (docs/RULES.md "Attract").
inline constexpr int kAttractBoardPages = 3;
inline constexpr double kAttractBoardPageSeconds = 6.0;

// Your spindle story: the cabinet's time with spindle on one card.
struct SpindleStory {
    std::uint64_t matches = 0;
    std::uint64_t needles = 0;
    std::uint64_t playSeconds = 0;
    std::optional<gameplay::ModeId> favouriteMode;
    std::uint64_t favouriteMatches = 0;
    int bestRank = 0; // gameplay::style::Rank as a number
    int bestCombo = 0;
    std::int64_t bestScore = 0;
    int medals = 0; // achievements earned (bronze or better)
    int silver = 0, gold = 0, platinum = 0; // at that tier or above
    int recordsHeld = 0;      // mode records standing
    std::string since;        // the first match's date, or empty
    bool operator==(const SpindleStory&) const = default;
};
SpindleStory spindleStory(const Progress& p, const Records& r);
// The same as board lines (the self-test log, and a screen too small for the card).
BoardPage storyPage(const SpindleStory& s);

} // namespace spindle::arcade
