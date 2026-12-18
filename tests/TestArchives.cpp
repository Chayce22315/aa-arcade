// 1.3: the spindle archives - data/archives.txt, the development notes and their milestones, the
// cabinet's own history, the attract card (arcade/Archives), and the champions records.ini keeps.

#include <algorithm>
#include <format>
#include <set>
#include <string>

#include "Test.hpp"
#include "arcade/Archives.hpp"
#include "assets/EmbeddedAssets.hpp"
#include "config/IniDocument.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;

namespace {

Progress progressFrom(std::string_view stats) {
    return Progress::parse(config::IniDocument::parse(std::string("[Stats]\n") + std::string(stats)));
}

bool refused(std::string_view text, std::string_view why) {
    std::string error;
    const bool none = !parseArchives(text, &error).has_value();
    if (none && error.find(why) == std::string::npos) test::fail(__FILE__, __LINE__, "unexpected reason: " + error);
    return none;
}

} // namespace

TEST_CASE(archives_the_shipped_file_has_the_history_and_all_twelve_notes) {
    const auto text = assets::embeddedText("archives.txt");
    REQUIRE(text.has_value());
    std::string error;
    const auto a = parseArchives(*text, &error);
    if (!a) test::fail(__FILE__, __LINE__, error);
    REQUIRE(a.has_value());
    // The real milestones, oldest first.
    REQUIRE(a->history.size() >= 8);
    CHECK_EQ(a->history.front().name, std::string("the first commit"));
    CHECK_EQ(a->history.front().date, std::string("2026-11-25"));
    const auto dated = [&a](std::string_view name) {
        for (const ArchiveEntry& e : a->history)
            if (e.name == name) return e.date;
        return std::string("<missing>");
    };
    CHECK_EQ(dated("spindle 1.0.1"), std::string("2026-11-26"));
    CHECK_EQ(dated("spindle 1.1.0"), std::string("2026-11-26"));
    CHECK_EQ(dated("1.2 beta (1.1.2)"), std::string("2026-11-30"));
    CHECK_EQ(dated("spindle 1.2.0"), std::string("2026-11-30"));
    CHECK_EQ(dated("spindle 1.2.1"), std::string("2026-12-11"));
    CHECK_EQ(a->history.back().date, std::string("2026-12"));
    // In date order (a month-only date is compared by its month).
    for (std::size_t i = 1; i < a->history.size(); ++i) {
        const std::string& before = a->history[i - 1].date;
        const std::string& after = a->history[i].date;
        const std::size_t n = std::min(before.size(), after.size());
        CHECK(before.substr(0, n) <= after.substr(0, n));
    }
    // Every rule has its note, and every note's text is there.
    REQUIRE(a->notes.size() == kDevNoteCount);
    for (const DevNoteRule& rule : kDevNoteRules) {
        const DevNoteText* n = a->note(rule.key);
        REQUIRE(n != nullptr);
        CHECK(!n->title.empty());
        CHECK(!n->lines.empty());
    }
}

TEST_CASE(archives_refuse_what_they_do_not_know) {
    CHECK(refused("[chapter]\nname = x\n", "unknown section"));
    CHECK(refused("[note nonsense]\ntitle = t\n| a\n", "no development note"));
    CHECK(refused("[note music]\ntitle = a\n| x\n[note music]\ntitle = b\n| y\n", "twice"));
    CHECK(refused("[version]\nname = x\ndate = soon\n| a\n", "date"));
    CHECK(refused("[version]\ndate = 2026-11-25\n| a\n", "without a name"));
    CHECK(refused("[note music]\n| x\n", "without a title"));
    CHECK(refused("[note music]\ntitle = t\n", "without any lines"));
    CHECK(refused("| stray\n", "before any section"));
    CHECK(refused("name = x\n", "before any section"));
    CHECK(refused("[version]\nname = x\ndate = 2026-11\ncolour = red\n", "unknown key"));
    CHECK(refused("[version\n", "']'"));
    CHECK(refused("[version]\nname = x\ndate = 2026-13\n", "date"));
    std::string many = "[version]\nname = x\ndate = 2026-11-25\n";
    for (std::size_t i = 0; i <= kMaxArchiveLines; ++i) many += "| line\n";
    CHECK(refused(many, "too many lines"));
    CHECK(refused("[version]\nname = x\ndate = 2026-11-25\n| " + std::string(kMaxArchiveLineLength + 1, 'x') + "\n", "too long"));
    // CRLF, comments and blank lines are fine; a single leading space after '|' is dropped.
    const auto ok = parseArchives("# c\r\n\r\n[version]\r\nname = a\r\ndate = 2026-11\r\n|  two spaces\r\n|\r\n");
    REQUIRE(ok.has_value());
    REQUIRE(ok->history.size() == 1);
    REQUIRE(ok->history[0].lines.size() == 2);
    CHECK_EQ(ok->history[0].lines[0], std::string(" two spaces"));
    CHECK_EQ(ok->history[0].lines[1], std::string());
}

TEST_CASE(archives_notes_unlock_at_their_milestones) {
    std::set<std::string_view> keys;
    for (const DevNoteRule& r : kDevNoteRules) {
        CHECK(keys.insert(r.key).second);
        CHECK(r.goal >= 1);
        CHECK(!r.hint.empty());
    }
    CHECK_EQ(devNotesUnlocked(Progress{}), 0);
    const Progress one = progressFrom("matches = 1\n");
    CHECK(devNoteUnlocked(*devNoteRule("first-day"), one));
    CHECK(!devNoteUnlocked(*devNoteRule("phones"), one));
    const Progress lots = progressFrom("matches = 10\nneedles = 1000\nspindles = 1\nplay_seconds = 3600\nonline_matches = 5\n"
                                       "christmas_matches = 1\nboss_rush_clears = 1\ncredits_watched = 1\nmodes_finished = battle, blitz, race\n");
    for (std::string_view key : {"first-day", "phones", "modes", "spindle-rank", "determinism", "music", "online", "relay", "christmas", "boss-rush", "goodbye"})
        CHECK(devNoteUnlocked(*devNoteRule(key), lots));
    CHECK(!devNoteUnlocked(*devNoteRule("medals"), lots)); // no achievements in that file
    CHECK_EQ(devNotesUnlocked(lots), 11);
    const Progress almost = progressFrom("matches = 9\nneedles = 999\nplay_seconds = 3599\nonline_matches = 4\nmodes_finished = battle, blitz\n");
    for (std::string_view key : {"phones", "modes", "determinism", "music", "relay"}) CHECK(!devNoteUnlocked(*devNoteRule(key), almost));
}

TEST_CASE(archives_sections_lock_notes_and_cycle_the_attract_card) {
    const auto a = parseArchives(*assets::embeddedText("archives.txt"));
    REQUIRE(a.has_value());
    const Progress fresh;
    const auto sections = archiveSections(*a, fresh, Records{});
    REQUIRE(sections.size() == 3);
    CHECK_EQ(sections[0].pages.size(), a->history.size());
    REQUIRE(sections[2].pages.size() == kDevNoteCount);
    const BoardPage& locked = sections[2].pages[1]; // "on phones": 10 games
    CHECK(locked.locked);
    CHECK(locked.text.empty());
    CHECK(locked.subtitle.find("locked - play 10 games (0 of 10)") != std::string::npos);
    const BoardPage& music = sections[2].pages[5];
    CHECK(music.subtitle.find("(0 of 60 minutes)") != std::string::npos);
    // The attract card: only the history while every note is locked, then the unlocked notes too.
    for (std::size_t n = 0; n < a->history.size() * 2; ++n) {
        const auto card = archiveCard(*a, fresh, n);
        REQUIRE(card.has_value());
        CHECK_EQ(card->title, a->history[n % a->history.size()].name);
    }
    const Progress played = progressFrom("matches = 1\n");
    const auto card = archiveCard(*a, played, a->history.size());
    REQUIRE(card.has_value());
    CHECK_EQ(card->title, a->note("first-day")->title);
    CHECK(!card->locked);
    CHECK(!archiveCard(Archives{}, played, 0).has_value());
}

TEST_CASE(archives_the_cabinet_page_names_firsts_holders_and_champions) {
    const Progress p = progressFrom("matches = 4\nfirst_match_date = 2026-12-02\nfirst_spindle_date = 2026-12-05\n");
    Records r;
    RecordCandidate c;
    c.score = 5000;
    c.rounds = 9;
    c.seconds = 60.0;
    c.won = true;
    c.bestRank = 3;
    c.name = "ACE";
    c.date = "2026-12-04";
    r.submit(ModeId::Battle, c);
    c.score = 9000;
    c.name = "BEE";
    c.date = "2026-12-06";
    r.submit(ModeId::Blitz, c);
    r.name(ModeId::Blitz, RecordKind::HighestScore, 9000, "BEE");
    CHECK(r.addChampion({"A1", true, "2026-12-07", 5, ModeId::Battle}));
    CHECK(r.addChampion({"NOVA", false, "2026-12-08", 16, ModeId::Chaos}));
    const auto pages = cabinetHistoryPages(p, r);
    REQUIRE(pages.size() == 2);
    const auto value = [&pages](std::string_view label) {
        for (const BoardLine& l : pages[0].lines)
            if (l.label == label) return l.value + (l.note.empty() ? "" : " / " + l.note);
        return std::string("<missing>");
    };
    CHECK_EQ(value("first game"), std::string("2026-12-02"));
    CHECK_EQ(value("first SPINDLE rank"), std::string("2026-12-05"));
    CHECK_EQ(value("records standing"), std::string("8 of 56"));
    CHECK_EQ(value("most records held"), std::string("ACE / 4 records")); // ACE: 4, BEE: 4 - A-Z first
    CHECK_EQ(value("highest score"), std::string("9 000 / BEE  blitz"));
    CHECK_EQ(value("oldest record standing"), std::string("battle, fastest win / ACE  2026-12-04"));
    CHECK_EQ(value("world champions"), std::string("2"));
    // Champions newest first.
    REQUIRE(pages[1].lines.size() == 2);
    CHECK_EQ(pages[1].lines[0].label, std::string("NOVA (cpu)"));
    CHECK_EQ(pages[1].lines[0].note, std::string("16 entrants, chaos"));
    CHECK_EQ(pages[1].lines[1].label, std::string("A1"));
}

TEST_CASE(records_keep_the_newest_champions_and_round_trip_them) {
    Records r;
    CHECK(!r.addChampion({"", true, "2026-12-07", 5, ModeId::Battle}));
    CHECK(!r.addChampion({"ACE", true, "2026-12-07", 1, ModeId::Battle}));
    CHECK(!r.addChampion({"ACE", true, "2026-12-07", 17, ModeId::Battle}));
    CHECK(!r.addChampion({"ACE", true, "2026-12-07", 4, ModeId::Teams}));
    CHECK(r.addChampion({"A|B", true, "not a date", 4, ModeId::Race}));
    REQUIRE(r.champions().size() == 1);
    CHECK_EQ(r.champions()[0].name, std::string("A B")); // championship.ini's characters become spaces
    CHECK_EQ(r.champions()[0].date, std::string());
    CHECK(r.empty()); // champions are not mode records
    for (int i = 0; i < static_cast<int>(kMaxChampions) + 3; ++i)
        CHECK(r.addChampion({std::format("C{}", i), i % 2 == 0, std::format("2026-12-{:02}", 1 + i % 28), 2 + i % 15, ModeId::Battle}));
    REQUIRE(r.champions().size() == kMaxChampions);
    CHECK_EQ(r.champions().back().name, std::format("C{}", kMaxChampions + 2));
    const Records back = Records::parse(config::IniDocument::parse(r.serialize()));
    CHECK(back == r);
    // A broken line is dropped, the rest kept.
    const Records partial = Records::parse(config::IniDocument::parse("[champions]\n1 = ACE | human | 2026-12-01 | 4 | battle\n2 = BAD | maybe | | 4 | battle\n"
                                                                      "3 = X | cpu | | 40 | battle\n4 = Y | cpu | | 4 | nowhere\n5 = Z | cpu | | 4\n"));
    REQUIRE(partial.champions().size() == 1);
    CHECK_EQ(partial.champions()[0].name, std::string("ACE"));
}

TEST_CASE(records_merge_joins_the_champions_by_date) {
    Records mine, theirs;
    mine.addChampion({"ACE", true, "2026-12-05", 4, ModeId::Battle});
    theirs.addChampion({"BEE", true, "2026-12-03", 8, ModeId::Blitz});
    theirs.addChampion({"ACE", true, "2026-12-05", 4, ModeId::Battle}); // the same one: kept once
    mine.merge(theirs);
    REQUIRE(mine.champions().size() == 2);
    CHECK_EQ(mine.champions()[0].name, std::string("BEE"));
    CHECK_EQ(mine.champions()[1].name, std::string("ACE"));
}
