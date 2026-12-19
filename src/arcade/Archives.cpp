#include "arcade/Archives.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <utility>

#include "arcade/HighScores.hpp"
#include "config/IniDocument.hpp"

namespace spindle::arcade {
namespace {

bool isYearMonth(std::string_view s) {
    if (s.size() != 7 || s[4] != '-') return false;
    for (std::size_t i : {0u, 1u, 2u, 3u, 5u, 6u})
        if (s[i] < '0' || s[i] > '9') return false;
    const int month = (s[5] - '0') * 10 + (s[6] - '0');
    return month >= 1 && month <= 12;
}

bool fail(std::string* error, int line, std::string_view why) {
    if (error) *error = std::format("line {}: {}", line, why);
    return false;
}

struct Parser {
    Archives out;
    enum class In { Nothing, Version, Note } in = In::Nothing;
    int sectionLine = 0;
    ArchiveEntry version;
    DevNoteText note;
    std::size_t lineCount = 0;

    bool finish(std::string* error) {
        switch (in) {
        case In::Nothing: return true;
        case In::Version:
            if (version.name.empty()) return fail(error, sectionLine, "a [version] without a name");
            if (!isIsoDate(version.date) && !isYearMonth(version.date)) return fail(error, sectionLine, "a [version] without a date (YYYY-MM-DD or YYYY-MM)");
            if (out.history.size() >= kMaxArchiveEntries) return fail(error, sectionLine, "too many [version] sections");
            out.history.push_back(std::move(version));
            break;
        case In::Note:
            if (note.title.empty()) return fail(error, sectionLine, "a note without a title");
            if (note.lines.empty()) return fail(error, sectionLine, "a note without any lines");
            out.notes.push_back(std::move(note));
            break;
        }
        version = {};
        note = {};
        lineCount = 0;
        in = In::Nothing;
        return true;
    }

    bool header(std::string_view inner, int lineNo, std::string* error) {
        if (!finish(error)) return false;
        sectionLine = lineNo;
        if (inner == "version") {
            in = In::Version;
            return true;
        }
        if (inner.starts_with("note ")) {
            const std::string key(config::trim(inner.substr(5)));
            if (!devNoteRule(key)) return fail(error, lineNo, std::format("no development note is called '{}'", key));
            if (out.note(key)) return fail(error, lineNo, std::format("note '{}' twice", key));
            in = In::Note;
            note.key = key;
            return true;
        }
        return fail(error, lineNo, std::format("unknown section [{}]", inner));
    }

    bool pair(std::string_view key, std::string_view value, int lineNo, std::string* error) {
        if (in == In::Version && key == "name") version.name = value;
        else if (in == In::Version && key == "date") version.date = value;
        else if (in == In::Note && key == "title") note.title = value;
        else if (in == In::Nothing) return fail(error, lineNo, "a key before any section");
        else return fail(error, lineNo, std::format("unknown key '{}'", key));
        return true;
    }

    bool text(std::string_view line, int lineNo, std::string* error) {
        if (in == In::Nothing) return fail(error, lineNo, "a '|' line before any section");
        if (++lineCount > kMaxArchiveLines) return fail(error, lineNo, "too many lines in one section");
        if (line.size() > kMaxArchiveLineLength) return fail(error, lineNo, "a line that is too long");
        (in == In::Version ? version.lines : note.lines).emplace_back(line);
        return true;
    }
};

BoardLine dateLine(std::string label, const std::string& date) {
    if (date.empty()) return {std::move(label), "not yet", {}, true};
    return {std::move(label), date, {}, false};
}

} // namespace

const DevNoteText* Archives::note(std::string_view key) const {
    for (const DevNoteText& n : notes)
        if (n.key == key) return &n;
    return nullptr;
}

std::optional<Archives> parseArchives(std::string_view text, std::string* error) {
    if (text.size() > kMaxArchiveBytes) {
        if (error) *error = "the archives are too long";
        return std::nullopt;
    }
    Parser p;
    int lineNo = 0;
    std::size_t pos = 0;
    while (pos <= text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view raw = text.substr(pos, end - pos);
        pos = end + 1;
        ++lineNo;
        while (!raw.empty() && (raw.back() == '\r' || raw.back() == ' ' || raw.back() == '\t')) raw.remove_suffix(1);
        const std::string_view line = config::trim(raw);
        if (line.empty() || line.front() == '#' || line.front() == ';') {
            if (end == text.size()) break;
            continue;
        }
        bool ok = true;
        if (line.front() == '[') {
            if (line.back() != ']') ok = fail(error, lineNo, "a section header without its ']'");
            else ok = p.header(config::trim(line.substr(1, line.size() - 2)), lineNo, error);
        } else if (line.front() == '|') {
            std::string_view body = line.substr(1);
            if (!body.empty() && body.front() == ' ') body.remove_prefix(1);
            ok = p.text(body, lineNo, error);
        } else if (const std::size_t eq = line.find('='); eq != std::string_view::npos) {
            ok = p.pair(config::trim(line.substr(0, eq)), config::trim(line.substr(eq + 1)), lineNo, error);
        } else {
            ok = fail(error, lineNo, "not a section, a key or a '|' line");
        }
        if (!ok) return std::nullopt;
        if (end == text.size()) break;
    }
    if (!p.finish(error)) return std::nullopt;
    return std::move(p.out);
}

const DevNoteRule* devNoteRule(std::string_view key) {
    for (const DevNoteRule& r : kDevNoteRules)
        if (r.key == key) return &r;
    return nullptr;
}

std::int64_t milestoneCount(Milestone m, const Progress& p) {
    const LifetimeStats& s = p.stats();
    const auto n = [](std::uint64_t v) { return static_cast<std::int64_t>(std::min<std::uint64_t>(v, 1ull << 62)); };
    switch (m) {
    case Milestone::Matches: return n(s.matches);
    case Milestone::ModesFinished: return modesFinishedCount(s);
    case Milestone::SpindleRanks: return n(s.spindles);
    case Milestone::NeedlesPlaced: return n(s.needles);
    case Milestone::PlaySeconds: return n(s.playSeconds);
    case Milestone::OnlineMatches: return n(s.onlineMatches);
    case Milestone::ChristmasMatches: return n(s.christmasMatches);
    case Milestone::Achievements: return p.earnedCount();
    case Milestone::BossRushClears: return n(s.bossRushClears);
    case Milestone::CreditsWatched: return n(s.creditsWatched);
    }
    return 0;
}

bool devNoteUnlocked(const DevNoteRule& rule, const Progress& p) { return milestoneCount(rule.milestone, p) >= rule.goal; }

int devNotesUnlocked(const Progress& p) {
    return static_cast<int>(std::count_if(kDevNoteRules.begin(), kDevNoteRules.end(), [&p](const DevNoteRule& r) { return devNoteUnlocked(r, p); }));
}

std::vector<BoardPage> historyPages(const Archives& a) {
    std::vector<BoardPage> pages;
    for (const ArchiveEntry& e : a.history) {
        BoardPage page;
        page.title = e.name;
        page.subtitle = e.date;
        page.text = e.lines;
        pages.push_back(std::move(page));
    }
    return pages;
}

std::vector<BoardPage> cabinetHistoryPages(const Progress& p, const Records& r) {
    const LifetimeStats& s = p.stats();
    std::vector<BoardPage> pages;

    BoardPage firsts;
    firsts.title = "this cabinet";
    firsts.subtitle = "its firsts, its records and who holds them";
    firsts.lines.push_back(dateLine("first game", s.firstMatchDate));
    firsts.lines.push_back(dateLine("first SPINDLE rank", s.firstSpindleDate));
    firsts.lines.push_back({"games played", groupedNumber(static_cast<std::int64_t>(std::min<std::uint64_t>(s.matches, 1ull << 62))), {}, false});
    int standing = 0;
    std::map<std::string, int> held; // initials -> records they hold
    const RecordEntry* topScore = nullptr;
    gameplay::ModeId topScoreMode = gameplay::ModeId::Battle;
    const RecordEntry* oldest = nullptr;
    gameplay::ModeId oldestMode = gameplay::ModeId::Battle;
    RecordKind oldestKind = RecordKind::FastestWin;
    for (gameplay::ModeId m : gameplay::kEveryMode)
        for (RecordKind k : kAllRecordKinds) {
            const RecordEntry& e = r.get(m, k);
            if (!e.set) continue;
            ++standing;
            if (!e.name.empty()) ++held[e.name];
            if (k == RecordKind::HighestScore && (!topScore || e.value > topScore->value)) {
                topScore = &e;
                topScoreMode = m;
            }
            if (!e.date.empty() && (!oldest || e.date < oldest->date)) {
                oldest = &e;
                oldestMode = m;
                oldestKind = k;
            }
        }
    firsts.lines.push_back({"records standing", std::format("{} of {}", standing, gameplay::kModeIdCount * kRecordKindCount), {}, standing == 0});
    // The holder of the most records (ties: the first in A-Z order).
    const auto most = std::max_element(held.begin(), held.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    if (most != held.end())
        firsts.lines.push_back({"most records held", most->first, std::format("{} record{}", most->second, most->second == 1 ? "" : "s"), false});
    else
        firsts.lines.push_back({"most records held", "nobody yet", {}, true});
    if (topScore)
        firsts.lines.push_back({"highest score", groupedNumber(topScore->value),
                                std::format("{}{}{}", topScore->name, topScore->name.empty() ? "" : "  ", gameplay::modeName(topScoreMode)), false});
    else
        firsts.lines.push_back({"highest score", "none yet", {}, true});
    if (oldest)
        firsts.lines.push_back({"oldest record standing", std::format("{}, {}", gameplay::modeName(oldestMode), recordName(oldestKind)),
                                std::format("{}{}{}", oldest->name, oldest->name.empty() ? "" : "  ", oldest->date), false});
    firsts.lines.push_back({"world champions", std::to_string(r.champions().size()), {}, r.champions().empty()});
    pages.push_back(std::move(firsts));

    // The champions, newest first.
    const auto& champs = r.champions();
    if (champs.empty()) {
        BoardPage none;
        none.title = "world champions";
        none.subtitle = "nobody has won a world championship here yet";
        none.text = {"a world championship is in the extras: 2 to 16 entrants, people and CPUs, in heats of up to four"};
        pages.push_back(std::move(none));
    } else {
        const std::size_t pageCount = (champs.size() + kChampionsPerPage - 1) / kChampionsPerPage;
        for (std::size_t pg = 0; pg < pageCount; ++pg) {
            BoardPage page;
            page.title = "world champions";
            page.subtitle = pageCount > 1 ? std::format("newest first - {} of {}", pg + 1, pageCount) : std::string("newest first");
            for (std::size_t i = pg * kChampionsPerPage; i < std::min(champs.size(), (pg + 1) * kChampionsPerPage); ++i) {
                const ChampionEntry& c = champs[champs.size() - 1 - i];
                page.lines.push_back({c.human ? c.name : std::format("{} (cpu)", c.name), c.date.empty() ? std::string("-") : c.date,
                                      std::format("{} entrants, {}", c.entrants, gameplay::modeName(c.mode)), false});
            }
            pages.push_back(std::move(page));
        }
    }
    return pages;
}

std::vector<BoardPage> devNotePages(const Archives& a, const Progress& p) {
    std::vector<BoardPage> pages;
    std::size_t number = 0;
    for (const DevNoteRule& rule : kDevNoteRules) {
        ++number;
        const DevNoteText* text = a.note(rule.key);
        if (!text) continue;
        BoardPage page;
        page.title = text->title;
        if (devNoteUnlocked(rule, p)) {
            page.subtitle = std::format("development note {} of {}", number, kDevNoteCount);
            page.text = text->lines;
        } else {
            page.locked = true;
            const std::int64_t have = std::min(milestoneCount(rule.milestone, p), rule.goal);
            page.subtitle = std::format("locked - {}", rule.hint);
            if (rule.milestone == Milestone::PlaySeconds)
                page.subtitle += std::format(" ({} of {} minutes)", have / 60, rule.goal / 60);
            else if (rule.goal > 1)
                page.subtitle += std::format(" ({} of {})", have, rule.goal);
        }
        pages.push_back(std::move(page));
    }
    return pages;
}

std::vector<BoardSection> archiveSections(const Archives& a, const Progress& p, const Records& r) {
    std::vector<BoardSection> out;
    if (auto h = historyPages(a); !h.empty()) out.push_back({"spindle's history", std::move(h)});
    out.push_back({"this cabinet", cabinetHistoryPages(p, r)});
    if (auto n = devNotePages(a, p); !n.empty()) out.push_back({"development notes", std::move(n)});
    return out;
}

std::optional<BoardPage> archiveCard(const Archives& a, const Progress& p, std::size_t n) {
    std::vector<BoardPage> cards = historyPages(a);
    for (BoardPage& page : devNotePages(a, p))
        if (!page.locked) cards.push_back(std::move(page));
    if (cards.empty()) return std::nullopt;
    return std::move(cards[n % cards.size()]);
}

} // namespace spindle::arcade
