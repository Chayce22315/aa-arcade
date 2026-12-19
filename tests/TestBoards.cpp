// 1.3: the boards the extras show - most played mode and ring, the statistics board, the records pages
// and your spindle story (arcade/Boards).

#include <cstdint>
#include <limits>
#include <string>

#include "Test.hpp"
#include "arcade/Boards.hpp"
#include "config/IniDocument.hpp"

using namespace spindle;
using namespace spindle::arcade;
using gameplay::ModeId;
using gameplay::PowerupKind;

namespace {

Progress progressFrom(std::string_view stats) {
    return Progress::parse(config::IniDocument::parse(std::string("[Stats]\n") + std::string(stats)));
}

const BoardLine* lineOf(const BoardPage& page, std::string_view label) {
    for (const BoardLine& l : page.lines)
        if (l.label == label) return &l;
    return nullptr;
}

} // namespace

TEST_CASE(boards_most_played_mode_and_ring_need_a_count_and_ties_go_low) {
    LifetimeStats s;
    CHECK(!mostPlayedMode(s).has_value());
    CHECK(!mostTakenRing(s).has_value());
    s.modeMatches[gameplay::modeIndex(ModeId::Blitz)] = 3;
    s.modeMatches[gameplay::modeIndex(ModeId::Chaos)] = 5;
    s.modeMatches[gameplay::modeIndex(ModeId::BossRush)] = 5;
    REQUIRE(mostPlayedMode(s).has_value());
    CHECK(*mostPlayedMode(s) == ModeId::Chaos); // a tie with boss rush: the lower index
    s.ringsByKind[static_cast<std::size_t>(PowerupKind::Twin)] = 2;
    s.ringsByKind[static_cast<std::size_t>(PowerupKind::Gold)] = 2;
    REQUIRE(mostTakenRing(s).has_value());
    CHECK(*mostTakenRing(s) == PowerupKind::Gold);
    s.ringsByKind[static_cast<std::size_t>(PowerupKind::Present)] = 9;
    CHECK(*mostTakenRing(s) == PowerupKind::Present);
}

TEST_CASE(boards_number_duration_and_rank_text) {
    CHECK_EQ(groupedNumber(0), std::string("0"));
    CHECK_EQ(groupedNumber(999), std::string("999"));
    CHECK_EQ(groupedNumber(12400), std::string("12 400"));
    CHECK_EQ(groupedNumber(1234567), std::string("1 234 567"));
    CHECK_EQ(groupedNumber(-1500), std::string("-1 500"));
    CHECK_EQ(groupedNumber(std::numeric_limits<std::int64_t>::min()), std::string("-9 223 372 036 854 775 808"));
    CHECK_EQ(durationText(30), std::string("30 s"));
    CHECK_EQ(durationText(45 * 60 + 10), std::string("45 min"));
    CHECK_EQ(durationText(2 * 3600 + 5 * 60), std::string("2 h 05 min"));
    CHECK_EQ(rankText(0), std::string("D"));
    CHECK_EQ(rankText(7), std::string("SPINDLE"));
    CHECK_EQ(rankText(8), std::string("-"));
    CHECK_EQ(recordValueText(RecordKind::FastestWin, 83'456), std::string("1:23.4"));
    CHECK_EQ(recordValueText(RecordKind::FastestWin, 3'723'000), std::string("1:02:03.0"));
    CHECK_EQ(recordValueText(RecordKind::LongestSurvival, 31), std::string("round 31"));
    CHECK_EQ(recordValueText(RecordKind::BestRank, 6), std::string("SSS"));
}

TEST_CASE(boards_statistics_cover_every_lifetime_counter) {
    const Progress p = progressFrom("matches = 12\nneedles = 340\nrounds_cleared = 50\nclose_calls = 7\nfires = 4\ncrowns = 3\nrings = 9\n"
                                    "high_scores = 2\nspindles = 1\nbest_score = 12400\nbest_round = 17\nmodes_finished = battle, blitz\n"
                                    "needles_fired = 400\nknockouts = 6\nmode_matches = battle:8, blitz:4\nrings_by_kind = gold:5, twin:4\n"
                                    "longest_match_seconds = 245\nplay_seconds = 3700\nbest_combo = 14\nbest_rank = 6\nflawless_wins = 1\n"
                                    "online_matches = 2\nchristmas_matches = 3\ncredits_watched = 1\nboss_rush_clears = 1\n"
                                    "first_match_date = 2026-12-01\nfirst_spindle_date = 2026-12-03\n");
    const auto pages = statisticsBoard(p);
    REQUIRE(static_cast<int>(pages.size()) == kStatisticsPages);
    const auto find = [&pages](std::string_view label) -> const BoardLine* {
        for (const BoardPage& page : pages)
            if (const BoardLine* l = lineOf(page, label)) return l;
        return nullptr;
    };
    const auto value = [&find](std::string_view label) { return find(label) ? find(label)->value : std::string("<missing>"); };
    CHECK_EQ(value("games played"), std::string("12"));
    CHECK_EQ(value("time played"), std::string("1 h 01 min"));
    CHECK_EQ(value("longest game"), std::string("4 min"));
    CHECK_EQ(value("rounds cleared"), std::string("50"));
    CHECK_EQ(value("needles placed"), std::string("340"));
    CHECK_EQ(value("needles fired"), std::string("400"));
    CHECK_EQ(value("knocked out"), std::string("6"));
    CHECK_EQ(value("close calls"), std::string("7"));
    CHECK_EQ(value("times on fire"), std::string("4"));
    CHECK_EQ(value("crowns taken"), std::string("3"));
    CHECK_EQ(value("best score"), std::string("12 400"));
    CHECK_EQ(value("best round"), std::string("17"));
    CHECK_EQ(value("longest combo"), std::string("14"));
    CHECK_EQ(value("best style rank"), std::string("SSS"));
    CHECK_EQ(value("SPINDLE ranks"), std::string("1"));
    CHECK_EQ(value("flawless wins"), std::string("1"));
    CHECK_EQ(value("initials on the boards"), std::string("2"));
    CHECK_EQ(value("first game"), std::string("2026-12-01"));
    CHECK_EQ(value("first SPINDLE"), std::string("2026-12-03"));
    CHECK_EQ(value("battle"), std::string("8"));
    CHECK_EQ(value("blitz"), std::string("4"));
    CHECK_EQ(value("boss rush"), std::string("0"));
    CHECK(find("boss rush") && find("boss rush")->faint);
    CHECK_EQ(find("battle") ? find("battle")->note : std::string(), std::string("finished"));
    CHECK_EQ(value("gold"), std::string("5"));
    CHECK_EQ(value("twin"), std::string("4"));
    CHECK_EQ(value("present"), std::string("0"));
    CHECK_EQ(value("online games"), std::string("2"));
    CHECK_EQ(value("christmas games"), std::string("3"));
    CHECK_EQ(value("boss rushes cleared"), std::string("1"));
    CHECK_EQ(value("credits watched"), std::string("1"));
    // The modes and rings pages name the most played and taken in their subtitle.
    CHECK(pages[2].subtitle.find("most played: battle") != std::string::npos);
    CHECK(pages[2].subtitle.find("2 of 14 modes finished") != std::string::npos);
    CHECK(pages[3].subtitle.find("9 rings taken - most often gold") != std::string::npos);
    REQUIRE(pages[2].icon.has_value());
    CHECK(*pages[2].icon == ModeId::Battle);
}

TEST_CASE(boards_an_empty_cabinet_reads_none_yet_and_not_yet) {
    const Progress p;
    const auto pages = statisticsBoard(p);
    const BoardLine* first = lineOf(pages[1], "first game");
    REQUIRE(first != nullptr);
    CHECK_EQ(first->value, std::string("not yet"));
    CHECK(first->faint);
    CHECK_EQ(lineOf(pages[1], "best style rank")->value, std::string("-"));
    CHECK_EQ(pages[3].subtitle, std::string("no rings taken yet"));
    const BoardPage rec = recordsPage(Records{}, ModeId::Marathon);
    CHECK_EQ(rec.title, std::string("marathon"));
    REQUIRE(rec.lines.size() == kRecordKindCount);
    for (const BoardLine& l : rec.lines) {
        CHECK_EQ(l.value, std::string("none yet"));
        CHECK(l.faint);
    }
}

TEST_CASE(boards_records_pages_show_value_holder_and_date) {
    Records r;
    RecordCandidate c;
    c.score = 15300;
    c.rounds = 22;
    c.seconds = 95.25;
    c.won = true;
    c.bestRank = 7;
    c.name = "ACE";
    c.date = "2026-12-17";
    r.submit(ModeId::Infinite, c);
    const auto pages = recordsPages(r);
    REQUIRE(pages.size() == gameplay::kModeIdCount);
    const BoardPage& page = pages[gameplay::modeIndex(ModeId::Infinite)];
    CHECK_EQ(page.title, std::string("infinite arcade"));
    REQUIRE(page.icon.has_value());
    const BoardLine* fastest = lineOf(page, "fastest win");
    REQUIRE(fastest != nullptr);
    CHECK_EQ(fastest->value, std::string("1:35.2"));
    CHECK_EQ(fastest->note, std::string("ACE  2026-12-17"));
    CHECK_EQ(lineOf(page, "highest score")->value, std::string("15 300"));
    CHECK_EQ(lineOf(page, "longest survival")->value, std::string("round 22"));
    CHECK_EQ(lineOf(page, "best style rank")->value, std::string("SPINDLE"));
}

TEST_CASE(boards_the_story_sums_the_cabinet_up) {
    const Progress p = progressFrom("matches = 30\nneedles = 900\nmode_matches = chaos:12, battle:12, race:6\nbest_rank = 5\nbest_combo = 21\n"
                                    "best_score = 40000\nplay_seconds = 5400\nfirst_match_date = 2026-11-27\n");
    Records r;
    RecordCandidate c;
    c.score = 900;
    c.rounds = 3;
    c.name = "B";
    r.submit(ModeId::Race, c);
    const SpindleStory s = spindleStory(p, r);
    CHECK_EQ(s.matches, 30u);
    CHECK_EQ(s.needles, 900u);
    REQUIRE(s.favouriteMode.has_value());
    CHECK(*s.favouriteMode == ModeId::Battle); // battle and chaos tie at 12: the lower index
    CHECK_EQ(s.favouriteMatches, 12u);
    CHECK_EQ(s.bestRank, 5);
    CHECK_EQ(s.bestCombo, 21);
    CHECK_EQ(s.bestScore, 40000);
    CHECK_EQ(s.recordsHeld, 2); // highest score and longest survival in race
    CHECK_EQ(s.since, std::string("2026-11-27"));
    CHECK_EQ(s.medals, p.medalCount(Tier::Bronze));
    const BoardPage page = storyPage(s);
    CHECK_EQ(lineOf(page, "favourite mode")->value, std::string("battle"));
    CHECK_EQ(lineOf(page, "best style rank")->value, std::string("SS"));
    CHECK_EQ(lineOf(page, "time played")->value, std::string("1 h 30 min"));
    CHECK(page.subtitle.find("since 2026-11-27") != std::string::npos);
}
