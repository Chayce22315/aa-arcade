#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "config/IniDocument.hpp"
#include "gameplay/Modes.hpp"

// The cabinet's personal records (1.3), per game mode: the fastest win, the highest score, the longest
// survival and the best style rank, each with who set it and when. Cabinet-wide like the high score
// tables, humans only. Persisted to records.ini. Pure code: the caller reads and writes the file.
namespace spindle::arcade {

enum class RecordKind { FastestWin, HighestScore, LongestSurvival, BestRank };
inline constexpr std::size_t kRecordKindCount = 4;
inline constexpr std::array<RecordKind, kRecordKindCount> kAllRecordKinds{RecordKind::FastestWin, RecordKind::HighestScore,
                                                                          RecordKind::LongestSurvival, RecordKind::BestRank};
std::string_view recordKey(RecordKind k);  // records.ini: "fastest_win" ...
std::string_view recordName(RecordKind k); // shown: "fastest win" ...

// Sanity limits for records.ini and for submit(): a value outside them is not a record.
inline constexpr std::int64_t kMaxRecordMillis = 24LL * 3600 * 1000; // a day-long match is a broken clock
inline constexpr std::int64_t kMaxRecordRounds = 100'000;

struct RecordEntry {
    bool set = false;
    // FastestWin: match milliseconds (lower is better). HighestScore: points. LongestSurvival: the
    // round reached. BestRank: gameplay::style::Rank as a number (D = 0 ... SPINDLE = 7).
    std::int64_t value = 0;
    std::string name; // initials (A-Z 0-9), may be empty
    std::string date; // YYYY-MM-DD, may be empty
    bool operator==(const RecordEntry&) const = default;
};

// One human's finished match (or, for the extras, run).
struct RecordCandidate {
    std::int64_t score = 0;
    int rounds = 0;        // the round reached
    double seconds = 0.0;  // match time
    bool won = false;      // won the match, or completed the run (only then can it be the fastest win)
    int bestRank = 0;      // gameplay::style::Rank as a number
    std::string name;
    std::string date;
};

// Whether value a beats the record value b for this kind (a tie never does).
bool recordBeats(RecordKind k, std::int64_t a, std::int64_t b);
// "12 400": digits in groups of three, as the boards show numbers.
std::string groupedNumber(std::int64_t n);
// A record's value as shown: "1:23.4" (fastest win), "12 400", "round 31", "SSS".
std::string recordValueText(RecordKind k, std::int64_t value);

// The world champions (1.3, docs/RULES.md "Archives"): every championship that crowned someone on
// this cabinet, oldest first. Only the newest kMaxChampions are kept.
inline constexpr std::size_t kMaxChampions = 20;
struct ChampionEntry {
    std::string name;  // as entered: initials or a CPU's name (arcade::sanitizeEntrantName)
    bool human = false;
    std::string date;  // YYYY-MM-DD, may be empty
    int entrants = 0;  // 2..16
    gameplay::ModeId mode = gameplay::ModeId::Battle;
    bool operator==(const ChampionEntry&) const = default;
};

class Records {
public:
    const RecordEntry& get(gameplay::ModeId mode, RecordKind kind) const;
    // Sets every record the candidate beats; returns those, in RecordKind order. A first record needs a
    // meaningful value: a win, a score or round above zero, a rank above D.
    std::vector<RecordKind> submit(gameplay::ModeId mode, const RecordCandidate& c);
    // Names a record that still stands at `value` and has no holder yet (initials shot after the
    // match). False when it was beaten since, is named already, or the name cleans to nothing.
    bool name(gameplay::ModeId mode, RecordKind kind, std::int64_t value, std::string_view holder);
    // A backup's records join these: the better of each (on a tie this side's holder stays), and the
    // champions of both sides by date.
    void merge(const Records& other);
    bool empty() const; // no mode records (the champions do not count)
    void clear(gameplay::ModeId mode);
    void clearAll() { *this = Records{}; }
    // A championship crowned someone. False (nothing kept) when the name cleans to nothing, the count is
    // not 2..16 or the mode cannot host a championship.
    bool addChampion(ChampionEntry e);
    const std::vector<ChampionEntry>& champions() const { return champions_; }

    std::string serialize() const;
    // Unknown sections and keys are ignored; an entry with a bad value is dropped, a bad name or date
    // is cleaned (non A-Z 0-9 removed) or emptied.
    static Records parse(const config::IniDocument& doc);
    bool operator==(const Records&) const = default;

private:
    RecordEntry& at(gameplay::ModeId mode, RecordKind kind);

    std::array<std::array<RecordEntry, kRecordKindCount>, gameplay::kModeIdCount> modes_{};
    std::vector<ChampionEntry> champions_; // oldest first, at most kMaxChampions
};

} // namespace spindle::arcade
