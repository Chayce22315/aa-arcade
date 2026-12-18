#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arcade/Boards.hpp"
#include "arcade/Progress.hpp"
#include "arcade/Records.hpp"

// The spindle archives (docs/RULES.md "Archives"): the history in data/archives.txt, the cabinet's own
// history from its saves, and twelve development notes that unlock with milestones. Pure code.
namespace spindle::arcade {

inline constexpr std::size_t kMaxArchiveEntries = 32;     // [version] sections
inline constexpr std::size_t kMaxArchiveLines = 12;       // "| " lines per section
inline constexpr std::size_t kMaxArchiveLineLength = 160; // bytes
inline constexpr std::size_t kMaxArchiveBytes = 64u * 1024u;

// One milestone of spindle's history.
struct ArchiveEntry {
    std::string name;
    std::string date; // YYYY-MM-DD or YYYY-MM
    std::vector<std::string> lines;
    bool operator==(const ArchiveEntry&) const = default;
};

// A development note's text, by the key of the rule that unlocks it.
struct DevNoteText {
    std::string key;
    std::string title;
    std::vector<std::string> lines;
    bool operator==(const DevNoteText&) const = default;
};

struct Archives {
    std::vector<ArchiveEntry> history; // in the file's order (oldest first)
    std::vector<DevNoteText> notes;    // in the file's order
    const DevNoteText* note(std::string_view key) const;
    bool empty() const { return history.empty() && notes.empty(); }
    bool operator==(const Archives&) const = default;
};

// data/archives.txt. Refuses (nullopt, a reason with its line in *error) anything it does not know: a
// section other than [version] and [note <key>], a note key no rule has, a key other than name, date and
// title, a bad date, a section without its name or title, or too many sections, lines or bytes.
std::optional<Archives> parseArchives(std::string_view text, std::string* error = nullptr);

// What unlocks a development note: a lifetime count reaching a goal.
enum class Milestone {
    Matches,          // games played
    ModesFinished,    // different modes finished
    SpindleRanks,     // SPINDLE ranks reached
    NeedlesPlaced,
    PlaySeconds,
    OnlineMatches,
    ChristmasMatches,
    Achievements,     // achievements earned
    BossRushClears,
    CreditsWatched,
};

struct DevNoteRule {
    std::string_view key;
    Milestone milestone = Milestone::Matches;
    std::int64_t goal = 1;
    std::string_view hint; // shown while it is locked: "play 10 games"
};

// The goals (uncalibrated): one per note, in the order the archives show them.
inline constexpr std::int64_t kNoteFirstDayGames = 1;
inline constexpr std::int64_t kNotePhonesGames = 10;
inline constexpr std::int64_t kNoteModesFinished = 3;
inline constexpr std::int64_t kNoteSpindleRanks = 1;
inline constexpr std::int64_t kNoteDeterminismNeedles = 1000;
inline constexpr std::int64_t kNoteMusicSeconds = 3600;
inline constexpr std::int64_t kNoteOnlineGames = 1;
inline constexpr std::int64_t kNoteRelayGames = 5;
inline constexpr std::int64_t kNoteChristmasGames = 1;
inline constexpr std::int64_t kNoteMedalsEarned = 10;
inline constexpr std::int64_t kNoteBossRushClears = 1;
inline constexpr std::int64_t kNoteCreditsWatched = 1;

inline constexpr std::size_t kDevNoteCount = 12;
inline constexpr std::array<DevNoteRule, kDevNoteCount> kDevNoteRules{{
    {"first-day", Milestone::Matches, kNoteFirstDayGames, "play a game"},
    {"phones", Milestone::Matches, kNotePhonesGames, "play 10 games"},
    {"modes", Milestone::ModesFinished, kNoteModesFinished, "finish a game in 3 different modes"},
    {"spindle-rank", Milestone::SpindleRanks, kNoteSpindleRanks, "reach the SPINDLE rank"},
    {"determinism", Milestone::NeedlesPlaced, kNoteDeterminismNeedles, "place 1,000 needles"},
    {"music", Milestone::PlaySeconds, kNoteMusicSeconds, "play for an hour in all"},
    {"online", Milestone::OnlineMatches, kNoteOnlineGames, "finish an online game"},
    {"relay", Milestone::OnlineMatches, kNoteRelayGames, "finish 5 online games"},
    {"christmas", Milestone::ChristmasMatches, kNoteChristmasGames, "play a game at christmas"},
    {"medals", Milestone::Achievements, kNoteMedalsEarned, "earn 10 achievements"},
    {"boss-rush", Milestone::BossRushClears, kNoteBossRushClears, "clear a boss rush"},
    {"goodbye", Milestone::CreditsWatched, kNoteCreditsWatched, "watch the credits to the end"},
}};
const DevNoteRule* devNoteRule(std::string_view key);

std::int64_t milestoneCount(Milestone m, const Progress& p);
bool devNoteUnlocked(const DevNoteRule& rule, const Progress& p);
int devNotesUnlocked(const Progress& p);

// The archives' sections: spindle's history, the cabinet's own (its firsts, records and champions),
// and the development notes (a locked one shows its title and how to unlock it).
inline constexpr std::size_t kChampionsPerPage = 10;
std::vector<BoardPage> historyPages(const Archives& a);
std::vector<BoardPage> cabinetHistoryPages(const Progress& p, const Records& r);
std::vector<BoardPage> devNotePages(const Archives& a, const Progress& p);
std::vector<BoardSection> archiveSections(const Archives& a, const Progress& p, const Records& r);

// The attract loop's archive card: the n-th of the history entries and the unlocked notes, wrapping;
// nullopt when there is nothing to show.
std::optional<BoardPage> archiveCard(const Archives& a, const Progress& p, std::size_t n);

} // namespace spindle::arcade
