#include "arcade/Records.hpp"

#include <algorithm>
#include <cmath>
#include <format>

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
    return r;
}

} // namespace spindle::arcade
