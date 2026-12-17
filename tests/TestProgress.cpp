// Lifetime stats, achievements and unlockable looks (arcade/Progress), and the arcade awarding them.

#include "Test.hpp"
#include "arcade/Progress.hpp"

using namespace spindle;
using arcade::Achievement;
using arcade::Look;
using arcade::Progress;
using arcade::StationProgress;

TEST_CASE(progress_achievements_are_earned_once_at_their_thresholds) {
    Progress p;
    StationProgress s;
    CHECK(p.update(s).empty());
    s.needles = 1;
    auto got = p.update(s);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::FirstPin);
    CHECK(p.update(s).empty()); // once per cabinet
    s.round = 10;
    s.closeCalls = 4;
    s.ignitions = 2;
    got = p.update(s);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::Round10);
    s.closeCalls = 5;
    s.ignitions = 3;
    s.crowns = 5;
    s.rings = 5;
    s.score = 100'000;
    got = p.update(s);
    CHECK(p.earned(Achievement::CloseShaves) && p.earned(Achievement::HotHands) && p.earned(Achievement::Crowned));
    CHECK(p.earned(Achievement::Royalty) && p.earned(Achievement::RingCollector));
    CHECK(p.earned(Achievement::TenThousand) && p.earned(Achievement::SixFigures));
    CHECK(!p.earned(Achievement::Round25) && !p.earned(Achievement::Flawless));
    s.finished = true;
    s.won = true;
    s.flawless = true;
    got = p.update(s);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::Flawless);
}

TEST_CASE(progress_looks_unlock_with_their_achievement_and_stay_off_while_locked) {
    Progress p;
    CHECK(!p.unlocked(Look::BlueFlames));
    p.setLook(Look::BlueFlames, true);
    CHECK(!p.lookOn(Look::BlueFlames)); // locked: stays off
    StationProgress s;
    s.ignitions = 3;
    p.update(s);
    CHECK(p.unlocked(Look::BlueFlames));
    CHECK(p.lookOn(Look::BlueFlames)); // a new look starts on
    p.setLook(Look::BlueFlames, false);
    CHECK(!p.lookOn(Look::BlueFlames));
    CHECK(!p.unlocked(Look::RoyalCrown) && !p.unlocked(Look::Trails));
}

TEST_CASE(progress_lifetime_stats_complete_tourist_and_thousand_needles) {
    Progress p;
    StationProgress s;
    s.needles = 120;
    s.score = 4200;
    s.round = 7;
    for (gameplay::ModeId m : gameplay::kVoteModes) {
        CHECK(!p.earned(Achievement::Tourist));
        s.mode = m;
        p.countMatch();
        p.addMatch(s, 6);
    }
    CHECK(p.earned(Achievement::Tourist));
    CHECK_EQ(p.stats().matches, std::uint64_t{gameplay::kVoteModeCount});
    CHECK_EQ(p.stats().needles, std::uint64_t{120 * gameplay::kVoteModeCount});
    CHECK(p.earned(Achievement::ThousandNeedles));
    CHECK_EQ(p.stats().roundsCleared, std::uint64_t{6 * gameplay::kVoteModeCount});
    CHECK_EQ(p.stats().bestScore, std::int64_t{4200});
    CHECK_EQ(p.stats().bestRound, 7);
    // Lifetime needles plus this match's count during play.
    Progress q;
    StationProgress live;
    live.needles = 999;
    q.update(live);
    CHECK(!q.earned(Achievement::ThousandNeedles));
    live.needles = 1000;
    q.update(live);
    CHECK(q.earned(Achievement::ThousandNeedles));
}

TEST_CASE(progress_round_trips_through_its_ini_and_resets) {
    Progress p;
    StationProgress s;
    s.needles = 3;
    s.ignitions = 3;
    s.round = 25;
    s.mode = gameplay::ModeId::Chaos;
    p.update(s);
    p.countMatch();
    p.addMatch(s, 24);
    p.addHighScore();
    p.setLook(Look::Trails, false);
    const Progress back = Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK(back == p);
    CHECK(back.earned(Achievement::OnTheBoard));
    CHECK(back.lookOn(Look::BlueFlames) && !back.lookOn(Look::Trails) && back.unlocked(Look::Trails));
    CHECK(back.stats().modesFinished == (1u << static_cast<unsigned>(gameplay::ModeId::Chaos)));
    // A hand-edited file cannot switch on a look it has not unlocked.
    const Progress forged = Progress::parse(config::IniDocument::parse("[Looks]\nroyal_crown = 1\n"));
    CHECK(!forged.lookOn(Look::RoyalCrown));
    Progress r = back;
    r.reset();
    CHECK(r == Progress{});
    CHECK_EQ(r.earnedCount(), 0);
}

TEST_CASE(progress_the_1_2_1_achievements_keep_their_keys) {
    // progress.ini and Game Center read these keys: they never change.
    CHECK_EQ(arcade::kAchievementCount, std::size_t{20});
    CHECK_EQ(arcade::achievementInfo(Achievement::LongDistance).key, std::string_view("long_distance"));
    CHECK_EQ(arcade::achievementInfo(Achievement::PurplePatch).key, std::string_view("purple_patch"));
    CHECK_EQ(arcade::achievementInfo(Achievement::SnowedIn).key, std::string_view("snowed_in"));
    CHECK_EQ(arcade::achievementInfo(Achievement::Unwrapped).key, std::string_view("unwrapped"));
    CHECK_EQ(arcade::achievementInfo(Achievement::DoorOpener).key, std::string_view("door_opener"));
    CHECK_EQ(arcade::achievementInfo(Achievement::AllWrappedUp).key, std::string_view("all_wrapped_up"));
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) {
        const auto info = arcade::achievementInfo(static_cast<Achievement>(i));
        CHECK(!info.key.empty() && !info.name.empty() && !info.blurb.empty());
        for (std::size_t k = 0; k < i; ++k) CHECK(arcade::achievementInfo(static_cast<Achievement>(k)).key != info.key);
    }
}

TEST_CASE(progress_purple_patch_counts_spindle_ranks_over_the_cabinets_life) {
    Progress p;
    StationProgress s;
    s.spindles = 9;
    CHECK(p.update(s).empty());
    p.addMatch(s, 0);
    CHECK_EQ(p.stats().spindles, std::uint64_t{9});
    CHECK(!p.earned(Achievement::PurplePatch));
    StationProgress next;
    next.spindles = 1; // the tenth, live during the next match
    const auto got = p.update(next);
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::PurplePatch);
    CHECK(p.unlocked(arcade::unlockTheme(render::ThemeId::Spindle)));
    // The unwired 1.2.1 achievements are never earned by play alone.
    StationProgress big;
    big.needles = 5000;
    big.round = 99;
    big.score = 1'000'000;
    big.spindles = 50;
    p.update(big);
    p.addMatch(big, 98);
    for (Achievement a : {Achievement::LongDistance, Achievement::SnowedIn, Achievement::Unwrapped, Achievement::DoorOpener, Achievement::AllWrappedUp})
        CHECK(!p.earned(a));
}

TEST_CASE(progress_themes_and_skins_unlock_and_open_for_christmas) {
    using render::NeedleSkin;
    using render::ThemeId;
    Progress p;
    // Free from the start.
    for (ThemeId t : {ThemeId::Classic, ThemeId::Midnight, ThemeId::Paper, ThemeId::Sunset, ThemeId::Phosphor}) CHECK(p.themeAvailable(t, false));
    CHECK(p.skinAvailable(NeedleSkin::Classic, false) && p.skinAvailable(NeedleSkin::Neon, false));
    // Gated.
    CHECK(!p.themeAvailable(ThemeId::Spindle, false) && !p.themeAvailable(ThemeId::Festive, false));
    CHECK(!p.skinAvailable(NeedleSkin::Gold, false) && !p.skinAvailable(NeedleSkin::CandyCane, false));
    // The Christmas event opens the seasonal ones only, and only while it runs.
    CHECK(p.themeAvailable(ThemeId::Festive, true) && p.skinAvailable(NeedleSkin::CandyCane, true));
    CHECK(!p.themeAvailable(ThemeId::Spindle, true) && !p.skinAvailable(NeedleSkin::Gold, true));
    // Six figures unlocks gold needles; snowed in keeps the seasonal pair for good.
    StationProgress s;
    s.score = 100'000;
    p.update(s);
    CHECK(p.skinAvailable(NeedleSkin::Gold, false));
    const auto snowed = p.earn(Achievement::SnowedIn);
    REQUIRE(snowed.size() == std::size_t{1});
    CHECK(p.earn(Achievement::SnowedIn).empty()); // once
    CHECK(p.themeAvailable(ThemeId::Festive, false) && p.skinAvailable(NeedleSkin::CandyCane, false));
    CHECK_EQ(arcade::unlockText(arcade::achievementInfo(Achievement::SnowedIn)), std::string("festive theme + candy cane needles"));
    CHECK_EQ(arcade::unlockText(arcade::achievementInfo(Achievement::HotHands)), std::string("blue flames"));
    CHECK_EQ(arcade::unlockText(arcade::achievementInfo(Achievement::FirstPin)), std::string());
    // Looks still unlock as before.
    CHECK(!p.unlocked(arcade::unlockLook(Look::BlueFlames)));
    CHECK(p.unlocked(arcade::Unlock{}));
}

TEST_CASE(progress_pickers_cycle_over_available_choices_only) {
    using render::NeedleSkin;
    using render::ThemeId;
    Progress p;
    CHECK(p.cycleTheme(ThemeId::Classic, 1, false) == ThemeId::Midnight);
    CHECK(p.cycleTheme(ThemeId::Phosphor, 1, false) == ThemeId::Classic); // festive and spindle are skipped
    CHECK(p.cycleTheme(ThemeId::Classic, -1, false) == ThemeId::Phosphor);
    CHECK(p.cycleTheme(ThemeId::Phosphor, 1, true) == ThemeId::Festive);
    CHECK(p.cycleTheme(ThemeId::Spindle, 1, false) == ThemeId::Classic); // from a locked one
    CHECK(p.cycleSkin(NeedleSkin::Neon, 1, false) == NeedleSkin::Classic);
    CHECK(p.cycleSkin(NeedleSkin::Neon, 1, true) == NeedleSkin::CandyCane);
    CHECK(p.cycleSkin(NeedleSkin::Classic, -1, false) == NeedleSkin::Neon);
}

TEST_CASE(progress_spindles_round_trip_through_the_ini) {
    Progress p;
    StationProgress s;
    s.spindles = 4;
    p.addMatch(s, 0);
    p.earn(Achievement::SnowedIn);
    const Progress back = Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK(back == p);
    CHECK_EQ(back.stats().spindles, std::uint64_t{4});
    CHECK(back.earned(Achievement::SnowedIn));
}
