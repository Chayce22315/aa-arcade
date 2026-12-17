// The cabinet's personal records per mode (arcade/Records): what breaks a record, records.ini, merging.

#include <limits>
#include <string>
#include <vector>

#include "Test.hpp"
#include "arcade/Records.hpp"

using namespace spindle;
using arcade::RecordCandidate;
using arcade::RecordKind;
using arcade::Records;
using gameplay::ModeId;

namespace {

RecordCandidate run(std::int64_t score, int rounds, double seconds, bool won, int rank, std::string name = "ACE", std::string date = "2026-12-17") {
    RecordCandidate c;
    c.score = score;
    c.rounds = rounds;
    c.seconds = seconds;
    c.won = won;
    c.bestRank = rank;
    c.name = std::move(name);
    c.date = std::move(date);
    return c;
}

} // namespace

TEST_CASE(records_a_first_match_sets_every_meaningful_record) {
    Records r;
    CHECK(r.empty());
    const auto broke = r.submit(ModeId::Battle, run(4'500, 7, 83.25, true, 3));
    CHECK((broke == std::vector<RecordKind>{RecordKind::FastestWin, RecordKind::HighestScore, RecordKind::LongestSurvival, RecordKind::BestRank}));
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::FastestWin).value, std::int64_t{83'250});
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::HighestScore).value, std::int64_t{4'500});
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::LongestSurvival).value, std::int64_t{7});
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::BestRank).value, std::int64_t{3});
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::HighestScore).name, std::string("ACE"));
    CHECK_EQ(r.get(ModeId::Battle, RecordKind::HighestScore).date, std::string("2026-12-17"));
    CHECK(!r.get(ModeId::Marathon, RecordKind::HighestScore).set); // per mode
    // Nothing worth a record: no win, no score, no rounds, rank D.
    Records none;
    CHECK(none.submit(ModeId::Blitz, run(0, 0, 40.0, false, 0)).empty());
    CHECK(none.empty());
    // A loss can set a score but never the fastest win.
    const auto lost = none.submit(ModeId::Blitz, run(900, 3, 12.0, false, 0));
    CHECK((lost == std::vector<RecordKind>{RecordKind::HighestScore, RecordKind::LongestSurvival}));
    CHECK(!none.get(ModeId::Blitz, RecordKind::FastestWin).set);
}

TEST_CASE(records_ties_never_break_a_record) {
    Records r;
    r.submit(ModeId::Race, run(4'500, 7, 83.25, true, 3, "AAA"));
    CHECK(r.submit(ModeId::Race, run(4'500, 7, 83.25, true, 3, "BBB")).empty());
    CHECK_EQ(r.get(ModeId::Race, RecordKind::HighestScore).name, std::string("AAA"));
    CHECK(r.submit(ModeId::Race, run(4'499, 6, 90.0, true, 2, "CCC")).empty()); // worse everywhere
    const auto faster = r.submit(ModeId::Race, run(100, 2, 61.0, true, 1, "DDD"));
    CHECK((faster == std::vector<RecordKind>{RecordKind::FastestWin}));
    CHECK_EQ(r.get(ModeId::Race, RecordKind::FastestWin).value, std::int64_t{61'000});
    CHECK_EQ(r.get(ModeId::Race, RecordKind::FastestWin).name, std::string("DDD"));
    const auto better = r.submit(ModeId::Race, run(9'000, 12, 200.0, false, 7, "EEE"));
    CHECK((better == std::vector<RecordKind>{RecordKind::HighestScore, RecordKind::LongestSurvival, RecordKind::BestRank}));
    CHECK_EQ(r.get(ModeId::Race, RecordKind::BestRank).value, std::int64_t{7});
}

TEST_CASE(records_cover_the_extras_and_clean_what_they_keep) {
    Records r;
    r.submit(ModeId::Infinite, run(70'000, 41, 900.0, false, 6, "a.c-e!", "someday"));
    r.submit(ModeId::BossRush, run(30'000, 10, 400.5, true, 5, "BOSSES"));
    CHECK_EQ(r.get(ModeId::Infinite, RecordKind::LongestSurvival).value, std::int64_t{41});
    CHECK_EQ(r.get(ModeId::Infinite, RecordKind::LongestSurvival).name, std::string("ACE"));
    CHECK(r.get(ModeId::Infinite, RecordKind::LongestSurvival).date.empty());
    CHECK_EQ(r.get(ModeId::BossRush, RecordKind::FastestWin).value, std::int64_t{400'500});
    // Broken clocks and impossible values are not records.
    Records odd;
    CHECK(odd.submit(ModeId::Battle, run(-5, -1, std::numeric_limits<double>::infinity(), true, 12)).empty());
    CHECK(odd.submit(ModeId::Battle, run(0, 0, 3.0 * 24 * 3600, true, -3)).empty());
    CHECK(odd.empty());
    r.clear(ModeId::Infinite);
    CHECK(!r.get(ModeId::Infinite, RecordKind::HighestScore).set);
    CHECK(r.get(ModeId::BossRush, RecordKind::HighestScore).set);
    r.clearAll();
    CHECK(r.empty());
}

TEST_CASE(records_round_trip_through_records_ini) {
    Records r;
    r.submit(ModeId::Battle, run(4'500, 7, 83.25, true, 3));
    r.submit(ModeId::Gauntlet, run(12'000, 9, 300.0, true, 7, ""));
    r.submit(ModeId::Infinite, run(70'000, 41, 900.0, false, 6, "ZED", ""));
    const std::string text = r.serialize();
    CHECK(text.find("[battle]\nfastest_win = 83250, ACE, 2026-12-17\n") != std::string::npos);
    CHECK(text.find("[gauntlet]") != std::string::npos && text.find("[marathon]") == std::string::npos);
    const Records back = Records::parse(config::IniDocument::parse(text));
    CHECK(back == r);
    CHECK(Records::parse(config::IniDocument::parse(Records{}.serialize())) == Records{});
}

TEST_CASE(records_ini_garbage_is_dropped_or_cleaned) {
    const char* text = "[battle]\n"
                       "highest_score = -5, AAA, 2026-01-01\n" // negative: dropped
                       "fastest_win = soon\n"                  // not a number: dropped
                       "best_rank = 9, X, 2026-01-01\n"        // no such rank: dropped
                       "longest_survival = 12, a b-c!, 2026-13-45\n"
                       "[crown]\n"
                       "highest_score = 800\n"                 // no name or date: still a record
                       "fastest_win = 99999999999\n"           // longer than a day: dropped
                       "[nope]\n"
                       "highest_score = 1\n";
    const Records r = Records::parse(config::IniDocument::parse(text));
    CHECK(!r.get(ModeId::Battle, RecordKind::HighestScore).set);
    CHECK(!r.get(ModeId::Battle, RecordKind::FastestWin).set);
    CHECK(!r.get(ModeId::Battle, RecordKind::BestRank).set);
    const auto& survival = r.get(ModeId::Battle, RecordKind::LongestSurvival);
    CHECK(survival.set && survival.value == 12);
    CHECK_EQ(survival.name, std::string("ABC"));
    CHECK(survival.date.empty());
    const auto& crown = r.get(ModeId::Crown, RecordKind::HighestScore);
    CHECK(crown.set && crown.value == 800 && crown.name.empty() && crown.date.empty());
    CHECK(!r.get(ModeId::Crown, RecordKind::FastestWin).set);
}

TEST_CASE(records_merge_takes_the_better_of_each) {
    Records mine;
    mine.submit(ModeId::Battle, run(4'500, 7, 83.25, true, 3, "ME"));
    Records theirs;
    theirs.submit(ModeId::Battle, run(4'500, 9, 90.0, true, 5, "YOU")); // score ties, survives longer, slower
    theirs.submit(ModeId::Daily, run(2'000, 4, 50.0, false, 2, "YOU"));
    mine.merge(theirs);
    CHECK_EQ(mine.get(ModeId::Battle, RecordKind::HighestScore).name, std::string("ME")); // a tie keeps this side
    CHECK_EQ(mine.get(ModeId::Battle, RecordKind::FastestWin).name, std::string("ME"));
    CHECK_EQ(mine.get(ModeId::Battle, RecordKind::LongestSurvival).name, std::string("YOU"));
    CHECK_EQ(mine.get(ModeId::Battle, RecordKind::BestRank).value, std::int64_t{5});
    CHECK(mine.get(ModeId::Daily, RecordKind::HighestScore).set);
    Records again = mine;
    again.merge(theirs);
    CHECK(again == mine);
    CHECK(arcade::recordBeats(RecordKind::FastestWin, 10, 11) && !arcade::recordBeats(RecordKind::FastestWin, 11, 11));
    CHECK(arcade::recordBeats(RecordKind::HighestScore, 12, 11) && !arcade::recordBeats(RecordKind::HighestScore, 11, 11));
}
