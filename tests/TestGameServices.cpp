// Game Center's ids and reporting rules (engine/GameServicesIds): checked without a device.

#include <set>
#include <string>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "engine/GameServicesIds.hpp"

using namespace spindle;
using arcade::Achievement;
using players::SeatKind;

TEST_CASE(game_services_ids_are_built_from_the_save_file_keys) {
    CHECK(platform::achievementId(Achievement::FirstPin) == "spindle.ach.first_pin");
    CHECK(platform::achievementId(Achievement::ThousandNeedles) == "spindle.ach.thousand_needles");
    CHECK(platform::achievementId("all_wrapped_up") == "spindle.ach.all_wrapped_up");
    CHECK(platform::leaderboardId(gameplay::ModeId::Battle) == "spindle.lb.battle");
    CHECK(platform::leaderboardId(gameplay::ModeId::OneShot) == "spindle.lb.oneshot");
    CHECK(platform::leaderboardId(gameplay::ModeId::Gauntlet) == "spindle.lb.gauntlet");
}

TEST_CASE(game_services_ids_are_unique_and_valid) {
    std::set<std::string> seen;
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) {
        const std::string id = platform::achievementId(static_cast<Achievement>(i));
        CHECK(id.size() > platform::kAchievementIdPrefix.size()); // every achievement has a key
        CHECK(platform::validServiceId(id));
        CHECK(seen.insert(id).second);
    }
    // The 1.2.1 achievements added alongside (their keys come from Progress once they land).
    for (const char* key : {"long_distance", "purple_patch", "snowed_in", "unwrapped", "door_opener", "all_wrapped_up"})
        CHECK(platform::validServiceId(platform::achievementId(key)));
    for (gameplay::ModeId m : gameplay::kVoteModes) {
        const std::string id = platform::leaderboardId(m);
        CHECK(platform::validServiceId(id));
        CHECK(seen.insert(id).second);
    }
    CHECK(seen.size() == arcade::kAchievementCount + gameplay::kVoteModeCount);
}

TEST_CASE(game_services_id_check_rejects_what_app_store_connect_would) {
    CHECK(platform::validServiceId("spindle.lb.battle"));
    CHECK(platform::validServiceId("A_b.9"));
    CHECK(!platform::validServiceId(""));
    CHECK(!platform::validServiceId("spindle.ach.first pin"));
    CHECK(!platform::validServiceId("spindle-lb"));
    CHECK(!platform::validServiceId("spindle.lb.caf\xc3\xa9"));
    CHECK(platform::validServiceId(std::string(platform::kMaxServiceIdLength, 'a')));
    CHECK(!platform::validServiceId(std::string(platform::kMaxServiceIdLength + 1, 'a')));
}

TEST_CASE(game_services_score_goes_up_only_with_exactly_one_human) {
    arcade::MatchResult r;
    r.gameMode = gameplay::ModeId::Blitz;
    r.scores = {1200, 3400, 5600, 7800};

    CHECK(!platform::scoreSubmission(r)); // nobody (an all-empty line-up)

    r.lineup.seats = {SeatKind::Bot, SeatKind::Human, SeatKind::Bot, SeatKind::Empty};
    auto one = platform::scoreSubmission(r);
    REQUIRE(one.has_value());
    CHECK(one->leaderboard == "spindle.lb.blitz");
    CHECK(one->score == 3400);
    CHECK(one->station == 1);

    r.lineup.seats = {SeatKind::Human, SeatKind::Empty, SeatKind::Empty, SeatKind::Human};
    CHECK(!platform::scoreSubmission(r)); // two humans share the cabinet: nobody to credit

    r.lineup.seats = {SeatKind::Bot, SeatKind::Bot, SeatKind::Bot, SeatKind::Bot};
    CHECK(!platform::scoreSubmission(r)); // CPUs only

    r.lineup.seats = {SeatKind::Empty, SeatKind::Empty, SeatKind::Empty, SeatKind::Human};
    r.gameMode = gameplay::ModeId::Daily;
    auto last = platform::scoreSubmission(r);
    REQUIRE(last.has_value());
    CHECK(last->leaderboard == "spindle.lb.daily");
    CHECK(last->score == 7800);
}

TEST_CASE(game_services_achievements_are_reported_once_per_sign_in) {
    arcade::Progress p;
    platform::AchievementSync sync;
    CHECK(sync.take(p).empty());

    arcade::StationProgress s;
    s.needles = 1;
    (void)p.update(s); // first pin
    auto got = sync.take(p);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::FirstPin);
    CHECK(sync.take(p).empty()); // already handed out

    s.round = 10;
    (void)p.update(s);
    got = sync.take(p);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::Round10);

    sync.reset(); // a new sign-in hears about everything earned so far, in order
    got = sync.take(p);
    REQUIRE(got.size() == std::size_t{2});
    CHECK(got[0] == Achievement::FirstPin);
    CHECK(got[1] == Achievement::Round10);
    CHECK(sync.take(p).empty());

    // 1.3's goodbye, spindle has no Game Center id: earned, but never reported.
    (void)p.addCreditsWatched();
    CHECK(p.earned(Achievement::Goodbye));
    CHECK(sync.take(p).empty());
    sync.reset();
    CHECK_EQ(sync.take(p).size(), std::size_t{2});
}
