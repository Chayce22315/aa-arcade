#include "arcade/Records.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>

#include "arcade/Championship.hpp"
#include "arcade/HighScores.hpp"
#include "config/Numbers.hpp"
#include "gameplay/StyleMeter.hpp"

namespace spindle::arcade {
namespace {

bool valid(RecordKind k, std::int64_t v) {
    switch (k) {
    case RecordKind::FastestWin: return v > 0 && v <= kMaxRecordMillis;
    case RecordKind::HighestScore: return v > 0;
    case RecordKind::LongestSurvival: return v > 0 && v <= kMaxRecordRounds;
    case RecordKind::BestRank: return v > 0 && v < gameplay::style::kRankCount;
    }
    return false;
}

// The candidate's value for a kind, or 0 when it has none (0 is never valid()).
std::int64_t candidateValue(RecordKind k, const RecordCandidate& c) {
    switch (k) {
    case RecordKind::FastestWin:
        if (!c.won || !std::isfinite(c.seconds) || c.seconds <= 0.0 || c.seconds * 1000.0 > static_cast<double>(kMaxRecordMillis)) return 0;
        return std::max<std::int64_t>(1, std::llround(c.seconds * 1000.0));
    case RecordKind::HighestScore: return c.score;
    case RecordKind::LongestSurvival: return c.rounds;
    case RecordKind::BestRank: return c.bestRank;
    }
    return 0;
}

} // namespace

std::string_view recordKey(RecordKind k) {
    switch (k) {
    case RecordKind::FastestWin: return "fastest_win";
    case RecordKind::HighestScore: return "highest_score";
    case RecordKind::LongestSurvival: return "longest_survival";
    case RecordKind::BestRank: return "best_rank";
    }
    return "";
}

std::string_view recordName(RecordKind k) {
    switch (k) {
    case RecordKind::FastestWin: return "fastest win";
    case RecordKind::HighestScore: return "highest score";
    case RecordKind::LongestSurvival: return "longest survival";
    case RecordKind::BestRank: return "best style rank";
    }
    return "";
}

bool recordBeats(RecordKind k, std::int64_t a, std::int64_t b) { return k == RecordKind::FastestWin ? a < b : a > b; }

std::string recordValueText(RecordKind k, std::int64_t value) {
    switch (k) {
    case RecordKind::FastestWin: {
        const std::int64_t tenths = std::max<std::int64_t>(0, value) / 100;
        const std::int64_t minutes = tenths / 600, seconds = (tenths / 10) % 60, tenth = tenths % 10;
        if (minutes >= 60) return std::format("{}:{:02}:{:02}.{}", minutes / 60, minutes % 60, seconds, tenth);
        return std::format("{}:{:02}.{}", minutes, seconds, tenth);
    }
    case RecordKind::HighestScore: return groupedNumber(value);
    case RecordKind::LongestSurvival: return std::format("round {}", value);
    case RecordKind::BestRank:
        if (value < 0 || value >= gameplay::style::kRankCount) return "?";
        return std::string(gameplay::style::rankLetter(static_cast<gameplay::style::Rank>(value)));
    }
    return "";
}

std::string groupedNumber(std::int64_t n) {
    const bool negative = n < 0;
    const std::uint64_t magnitude = negative ? 0u - static_cast<std::uint64_t>(n) : static_cast<std::uint64_t>(n);
    const std::string digits = std::to_string(magnitude);
    std::string out = negative ? "-" : "";
    const std::size_t lead = digits.size() % 3 == 0 ? 3 : digits.size() % 3;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i >= lead && (i - lead) % 3 == 0) out += ' ';
        out += digits[i];
    }
    return out;
}

const RecordEntry& Records::get(gameplay::ModeId mode, RecordKind kind) const {
    static const RecordEntry kNone;
    const std::size_t m = gameplay::modeIndex(mode), k = static_cast<std::size_t>(kind);
    return m < modes_.size() && k < kRecordKindCount ? modes_[m][k] : kNone;
}

RecordEntry& Records::at(gameplay::ModeId mode, RecordKind kind) { return modes_[gameplay::modeIndex(mode)][static_cast<std::size_t>(kind)]; }

bool Records::name(gameplay::ModeId mode, RecordKind kind, std::int64_t value, std::string_view holder) {
    if (gameplay::modeIndex(mode) >= modes_.size()) return false;
    RecordEntry& e = at(mode, kind);
    std::string clean = sanitizeName(holder);
    if (!e.set || e.value != value || !e.name.empty() || clean.empty()) return false;
    e.name = std::move(clean);
    return true;
}

std::vector<RecordKind> Records::submit(gameplay::ModeId mode, const RecordCandidate& c) {
    std::vector<RecordKind> broke;
    if (gameplay::modeIndex(mode) >= modes_.size()) return broke;
    for (RecordKind k : kAllRecordKinds) {
        const std::int64_t v = candidateValue(k, c);
        if (!valid(k, v)) continue;
        RecordEntry& e = at(mode, k);
        if (e.set && !recordBeats(k, v, e.value)) continue;
        e = {true, v, sanitizeName(c.name), isIsoDate(c.date) ? c.date : std::string()};
        broke.push_back(k);
    }
    return broke;
}

void Records::merge(const Records& other) {
    for (std::size_t m = 0; m < modes_.size(); ++m)
        for (RecordKind k : kAllRecordKinds) {
            const auto i = static_cast<std::size_t>(k);
            const RecordEntry& theirs = other.modes_[m][i];
            RecordEntry& mine = modes_[m][i];
            if (theirs.set && valid(k, theirs.value) && (!mine.set || recordBeats(k, theirs.value, mine.value))) mine = theirs;
        }
    for (const ChampionEntry& e : other.champions_)
        if (std::find(champions_.begin(), champions_.end(), e) == champions_.end()) champions_.push_back(e);
    // By date (an unknown date counts as the oldest), keeping each side's order within a day.
    std::stable_sort(champions_.begin(), champions_.end(), [](const ChampionEntry& a, const ChampionEntry& b) { return a.date < b.date; });
    if (champions_.size() > kMaxChampions)
        champions_.erase(champions_.begin(), champions_.begin() + static_cast<std::ptrdiff_t>(champions_.size() - kMaxChampions));
}

bool Records::addChampion(ChampionEntry e) {
    e.name = sanitizeEntrantName(e.name);
    if (e.name.empty() || e.entrants < kMinEntrants || e.entrants > kMaxEntrants || !championshipModeAllowed(e.mode)) return false;
    if (!isIsoDate(e.date)) e.date.clear();
    champions_.push_back(std::move(e));
    if (champions_.size() > kMaxChampions) champions_.erase(champions_.begin());
    return true;
}

bool Records::empty() const {
    return std::all_of(modes_.begin(), modes_.end(), [](const auto& mode) {
        return std::none_of(mode.begin(), mode.end(), [](const RecordEntry& e) { return e.set; });
    });
}

void Records::clear(gameplay::ModeId mode) {
    if (gameplay::modeIndex(mode) < modes_.size()) modes_[gameplay::modeIndex(mode)] = {};
}

std::string Records::serialize() const {
    std::string out = "; spindle personal records, per game mode: value, initials, date (written by the game)\n"
                      "; fastest_win is in milliseconds, best_rank is the style rank as a number (1 = C ... 7 = SPINDLE)\n";
    for (gameplay::ModeId mode : gameplay::kEveryMode) {
        const auto& entries = modes_[gameplay::modeIndex(mode)];
        if (std::none_of(entries.begin(), entries.end(), [](const RecordEntry& e) { return e.set; })) continue;
        out += std::format("\n[{}]\n", gameplay::modeKey(mode));
        for (RecordKind k : kAllRecordKinds) {
            const RecordEntry& e = entries[static_cast<std::size_t>(k)];
            if (e.set) out += std::format("{} = {}, {}, {}\n", recordKey(k), e.value, e.name, e.date);
        }
    }
    if (!champions_.empty()) {
        out += "\n; world champions, oldest first: name | human or cpu | date | entrants | heat mode\n[champions]\n";
        for (std::size_t i = 0; i < champions_.size(); ++i) {
            const ChampionEntry& c = champions_[i];
            out += std::format("{} = {} | {} | {} | {} | {}\n", i + 1, c.name, c.human ? "human" : "cpu", c.date, c.entrants, gameplay::modeKey(c.mode));
        }
    }
    return out;
}

Records Records::parse(const config::IniDocument& doc) {
    Records r;
    for (gameplay::ModeId mode : gameplay::kEveryMode) {
        for (RecordKind k : kAllRecordKinds) {
            const auto text = doc.get(gameplay::modeKey(mode), recordKey(k));
            if (!text) continue;
            std::string_view rest = *text;
            std::array<std::string_view, 3> parts{};
            for (std::size_t i = 0; i < parts.size(); ++i) {
                const std::size_t comma = i + 1 < parts.size() ? rest.find(',') : std::string_view::npos;
                parts[i] = config::trim(rest.substr(0, comma));
                if (comma == std::string_view::npos) break;
                rest.remove_prefix(comma + 1);
            }
            const auto value = config::parseInteger(parts[0]);
            if (!value || !valid(k, static_cast<std::int64_t>(*value))) continue;
            r.at(mode, k) = {true, static_cast<std::int64_t>(*value), sanitizeName(parts[1]), isIsoDate(parts[2]) ? std::string(parts[2]) : std::string()};
        }
    }
    for (std::size_t i = 1; i <= kMaxChampions; ++i) {
        const auto text = doc.get("champions", std::to_string(i));
        if (!text) continue;
        std::array<std::string_view, 5> parts{};
        std::string_view rest = *text;
        std::size_t n = 0;
        for (; n < parts.size(); ++n) {
            const std::size_t bar = rest.find('|');
            parts[n] = config::trim(rest.substr(0, bar));
            if (bar == std::string_view::npos) break;
            rest.remove_prefix(bar + 1);
        }
        if (n != parts.size() - 1) continue; // not five fields
        const auto entrants = config::parseInteger(parts[3]);
        const auto mode = gameplay::modeFromKey(parts[4]);
        if (!entrants || !mode || (parts[1] != "human" && parts[1] != "cpu")) continue;
        if (*entrants < kMinEntrants || *entrants > kMaxEntrants) continue;
        r.addChampion({std::string(parts[0]), parts[1] == "human", std::string(parts[2]), static_cast<int>(*entrants), *mode});
    }
    return r;
}

} // namespace spindle::arcade
