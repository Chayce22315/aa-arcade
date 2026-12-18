// Lifetime stats, achievements and unlockable looks (arcade/Progress), and the arcade awarding them.

#include <cstdint>
#include <format>
#include <limits>
#include <string>
#include <string_view>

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
    CHECK_EQ(arcade::kAchievementCount, std::size_t{21});
    CHECK_EQ(arcade::kGameCenterAchievementCount, std::size_t{20}); // 1.3's goodbye has no Game Center id
    CHECK_EQ(arcade::achievementInfo(Achievement::Goodbye).key, std::string_view("goodbye_spindle"));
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

TEST_CASE(progress_goodbye_opens_the_curtain_call_theme) {
    using render::ThemeId;
    Progress p;
    CHECK(!p.themeAvailable(ThemeId::CurtainCall, false));
    CHECK(!p.themeAvailable(ThemeId::CurtainCall, true)); // not one of the Christmas event's
    REQUIRE(p.earn(Achievement::Goodbye).size() == std::size_t{1});
    CHECK(p.themeAvailable(ThemeId::CurtainCall, false));
    CHECK_EQ(arcade::unlockText(arcade::achievementInfo(Achievement::Goodbye)), std::string("curtain call theme"));
    CHECK(render::themeFromKey("curtain_call") == ThemeId::CurtainCall);
}

TEST_CASE(progress_platinum_theme_wants_every_medal_platinum) {
    using render::ThemeId;
    // Every achievement earned, all platinum but the last one's tier, which `lastTier` sets.
    const auto withTiers = [](std::string_view lastTier) {
        std::string ini = "[Achievements]\n";
        for (std::size_t i = 0; i < arcade::kAchievementCount; ++i)
            ini += std::format("{} = 1\n", arcade::achievementInfo(static_cast<Achievement>(i)).key);
        ini += "[Tiers]\n";
        for (std::size_t i = 0; i < arcade::kAchievementCount; ++i)
            ini += std::format("{} = {}\n", arcade::achievementInfo(static_cast<Achievement>(i)).key,
                               i + 1 == arcade::kAchievementCount ? lastTier : std::string_view("platinum"));
        return Progress::parse(config::IniDocument::parse(ini));
    };
    CHECK(!Progress{}.themeAvailable(ThemeId::Platinum, true));
    const Progress almost = withTiers("gold");
    CHECK(!almost.allPlatinum() && !almost.themeAvailable(ThemeId::Platinum, false));
    const Progress all = withTiers("platinum");
    CHECK(all.allPlatinum() && all.themeAvailable(ThemeId::Platinum, false));
    CHECK_EQ(render::themeKey(ThemeId::Platinum), std::string_view("platinum"));
}

TEST_CASE(progress_pickers_cycle_over_available_choices_only) {
    using render::NeedleSkin;
    using render::ThemeId;
    Progress p;
    CHECK(p.cycleTheme(ThemeId::Classic, 1, false) == ThemeId::Midnight);
    CHECK(p.cycleTheme(ThemeId::Phosphor, 1, false) == ThemeId::Classic); // festive, spindle and platinum are skipped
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

// ------------------------------------------------------------------ 1.3: medal tiers, stats, merge

using arcade::Tier;
using arcade::TierUp;

TEST_CASE(progress_every_tier_rule_is_ordered_and_described) {
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) {
        const auto a = static_cast<Achievement>(i);
        const arcade::TierRule rule = arcade::tierRule(a);
        CHECK(rule.steps[0] > 0);
        CHECK(rule.steps[0] < rule.steps[1] && rule.steps[1] < rule.steps[2]);
        CHECK(rule.goal.find("{}") != std::string_view::npos);
        CHECK(arcade::tierGoal(a, Tier::None).empty() && arcade::tierGoal(a, Tier::Bronze).empty());
        for (Tier t : {Tier::Silver, Tier::Gold, Tier::Platinum}) {
            const std::string goal = arcade::tierGoal(a, t);
            CHECK(!goal.empty() && goal.find("{}") == std::string::npos);
        }
    }
    CHECK_EQ(arcade::tierGoal(Achievement::FirstPin, Tier::Silver), std::string("place 50 needles in one game"));
    CHECK_EQ(arcade::tierGoal(Achievement::SixFigures, Tier::Platinum), std::string("score 1000000 in one game"));
    CHECK_EQ(arcade::tierGoal(Achievement::Tourist, Tier::Silver), std::string("finish infinite arcade and boss rush too"));
    for (std::size_t t = 0; t < arcade::kTierCount; ++t) CHECK(arcade::tierFromName(arcade::tierName(static_cast<Tier>(t))) == static_cast<Tier>(t));
    CHECK(!arcade::tierFromName("diamond").has_value());
    CHECK(arcade::tierFromName("GOLD") == Tier::Gold);
}

TEST_CASE(progress_tier_ups_queue_once_above_bronze) {
    Progress p;
    StationProgress s;
    s.needles = 1;
    p.update(s);
    CHECK(p.tier(Achievement::FirstPin) == Tier::Bronze);
    CHECK(p.takeTierUps().empty()); // bronze arrives as the achievement itself
    s.needles = 49;
    p.update(s);
    CHECK(p.takeTierUps().empty());
    s.needles = 50;
    p.update(s);
    auto ups = p.takeTierUps();
    REQUIRE(ups.size() == std::size_t{1});
    CHECK(ups[0] == (TierUp{Achievement::FirstPin, Tier::Silver}));
    CHECK(p.takeTierUps().empty()); // drained
    s.needles = 250; // past gold straight to platinum: one tier-up
    p.update(s);
    ups = p.takeTierUps();
    REQUIRE(ups.size() == std::size_t{1});
    CHECK(ups[0] == (TierUp{Achievement::FirstPin, Tier::Platinum}));
    s.needles = 1; // a later, smaller match never lowers a tier
    p.update(s);
    CHECK(p.tier(Achievement::FirstPin) == Tier::Platinum);
    CHECK(p.takeTierUps().empty());
    // Waiting tier-ups are not progress: they are neither saved nor compared.
    Progress q;
    q.update(s);
    q.update(StationProgress{.needles = 60});
    Progress copy = q;
    CHECK(q.takeTierUps().size() == std::size_t{1});
    CHECK(q == copy);
    CHECK(Progress::parse(config::IniDocument::parse(copy.serialize())).takeTierUps().empty());
}

TEST_CASE(progress_tiers_count_the_live_match_once) {
    Progress p;
    StationProgress s;
    s.needles = 4'000;
    p.addMatch(s, 0); // thousand needles (bronze)
    REQUIRE(p.earned(Achievement::ThousandNeedles));
    StationProgress live;
    live.needles = 600;
    p.update(live); // 4600 with the live match
    CHECK(p.tier(Achievement::ThousandNeedles) == Tier::Bronze);
    p.addMatch(live, 0); // now in the lifetime stats: still 4600, not 5200
    CHECK_EQ(p.stats().needles, std::uint64_t{4'600});
    CHECK(p.tier(Achievement::ThousandNeedles) == Tier::Bronze);
    live.needles = 400;
    p.update(live); // 5000 with the live match: silver during play
    CHECK(p.tier(Achievement::ThousandNeedles) == Tier::Silver);
}

TEST_CASE(progress_tourist_tiers_need_the_extras_then_every_mode_again) {
    Progress p;
    StationProgress s;
    s.needles = 1;
    for (gameplay::ModeId m : gameplay::kVoteModes) {
        s.mode = m;
        p.countMatch(m, 60.0);
        p.addMatch(s, 1);
    }
    REQUIRE(p.earned(Achievement::Tourist));
    CHECK(p.tier(Achievement::Tourist) == Tier::Bronze);
    for (gameplay::ModeId m : {gameplay::ModeId::Infinite, gameplay::ModeId::BossRush}) {
        s.mode = m;
        p.countMatch(m, 60.0);
        p.addMatch(s, 1);
    }
    CHECK(p.tier(Achievement::Tourist) == Tier::Silver);
    for (int round = 0; round < 4; ++round)
        for (gameplay::ModeId m : gameplay::kVoteModes) {
            CHECK(p.tier(Achievement::Tourist) == Tier::Silver);
            p.countMatch(m, 60.0);
        }
    CHECK(p.tier(Achievement::Tourist) == Tier::Gold);
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Bounty)], std::uint64_t{5});
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::BossRush)], std::uint64_t{1});
}

TEST_CASE(progress_every_achievement_reaches_platinum) {
    Progress p;
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i) p.earn(static_cast<Achievement>(i));
    CHECK_EQ(p.medalCount(Tier::Bronze), static_cast<int>(arcade::kAchievementCount));
    CHECK_EQ(p.medalCount(Tier::Silver), 0);
    StationProgress big;
    big.needles = 50'000;
    big.round = 50;
    big.closeCalls = 35;
    big.ignitions = 12;
    big.crowns = 250;
    big.rings = 25;
    big.score = 1'000'000;
    big.spindles = 500;
    big.finished = big.won = big.flawless = true;
    big.mode = gameplay::ModeId::Battle;
    p.update(big);
    p.addMatch(big, 49);
    for (int k = 1; k < 40; ++k) p.addMatch(StationProgress{.finished = true, .won = true, .flawless = true}, 0);
    for (int k = 0; k < 100; ++k) p.addHighScore();
    for (gameplay::ModeId m : gameplay::kEveryMode) {
        p.addMatch(StationProgress{.mode = m}, 0);
        for (int k = 0; k < 20; ++k) p.countMatch(m, 30.0);
    }
    for (int k = 0; k < 150; ++k) p.addOnlineMatch();
    for (int k = 0; k < 50; ++k) p.addChristmasMatch();
    for (int k = 0; k < 10; ++k) p.addCreditsWatched();
    p.addPresents(400);
    for (int d = 1; d <= 25; ++d) p.recordDoor(d, 20'000, true);
    for (std::size_t i = 0; i < arcade::kAchievementCount; ++i)
        CHECK_EQ(arcade::tierName(p.tier(static_cast<Achievement>(i))), std::string_view("platinum"));
    CHECK(p.allPlatinum());
    CHECK_EQ(p.medalCount(Tier::Platinum), static_cast<int>(arcade::kAchievementCount));
    const Progress back = Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK(back == p);
    CHECK(back.allPlatinum());
}

TEST_CASE(progress_event_counters_earn_their_achievement_and_count) {
    Progress p;
    auto got = p.addOnlineMatch();
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::LongDistance);
    CHECK(p.addOnlineMatch().empty());
    CHECK_EQ(p.stats().onlineMatches, std::uint64_t{2});
    got = p.addChristmasMatch();
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::SnowedIn);
    got = p.addCreditsWatched();
    REQUIRE(got.size() == std::size_t{1});
    CHECK(got[0] == Achievement::Goodbye);
    // earn() alone still earns the bronze of these, without counting.
    Progress q;
    CHECK(q.earn(Achievement::Goodbye).size() == std::size_t{1});
    CHECK(q.tier(Achievement::Goodbye) == Tier::Bronze);
    CHECK_EQ(q.stats().creditsWatched, std::uint64_t{0});
    // A counter already past silver lifts the medal the moment it is earned.
    Progress r;
    for (int k = 0; k < 3; ++k) r.addCreditsWatched();
    CHECK(r.tier(Achievement::Goodbye) == Tier::Silver);
}

TEST_CASE(progress_match_time_and_new_stats_add_up) {
    Progress p;
    p.countMatch(gameplay::ModeId::Infinite, 125.4);
    p.countMatch(gameplay::ModeId::Battle, 80.6);
    p.countMatch(gameplay::ModeId::Battle, std::numeric_limits<double>::quiet_NaN()); // a match, no time
    p.countMatch(gameplay::ModeId::Battle, -5.0);
    CHECK_EQ(p.stats().matches, std::uint64_t{4});
    CHECK_EQ(p.stats().playSeconds, std::uint64_t{206});
    CHECK_EQ(p.stats().longestMatchSeconds, std::uint64_t{125});
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Battle)], std::uint64_t{3});
    StationProgress s;
    s.needlesFired = 30;
    s.needles = 25;
    s.knockedOut = true;
    s.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Gold)] = 2;
    s.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Present)] = 1;
    s.bestCombo = 14;
    s.bestRank = 5;
    s.spindles = 1;
    s.date = "2026-12-17";
    p.addMatch(s, 3);
    s.date = "2026-12-01"; // a match recorded later never moves the first dates
    s.bestRank = 99;      // clamped to SPINDLE
    s.knockedOut = false;
    p.addMatch(s, 3);
    const auto& st = p.stats();
    CHECK_EQ(st.needlesFired, std::uint64_t{60});
    CHECK_EQ(st.knockouts, std::uint64_t{1});
    CHECK_EQ(st.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Gold)], std::uint64_t{4});
    CHECK_EQ(st.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Present)], std::uint64_t{2});
    CHECK_EQ(st.bestCombo, 14);
    CHECK_EQ(st.bestRank, 7);
    CHECK_EQ(st.firstMatchDate, std::string("2026-12-17"));
    CHECK_EQ(st.firstSpindleDate, std::string("2026-12-17"));
    Progress bad;
    bad.addMatch(StationProgress{.date = "yesterday"}, 0);
    CHECK(bad.stats().firstMatchDate.empty());
}

TEST_CASE(progress_new_stats_and_tiers_round_trip_through_the_ini) {
    Progress p;
    StationProgress s;
    s.needles = 60;
    s.needlesFired = 70;
    s.score = 30'000;
    s.mode = gameplay::ModeId::BossRush;
    s.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Shield)] = 3;
    s.ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Present)] = 1;
    s.bestRank = 4;
    s.bestCombo = 9;
    s.spindles = 2;
    s.knockedOut = true;
    s.date = "2026-12-17";
    p.update(s);
    p.countMatch(gameplay::ModeId::BossRush, 95.0);
    p.addMatch(s, 4);
    p.addOnlineMatch();
    p.addChristmasMatch();
    p.addCreditsWatched();
    const std::string text = p.serialize();
    CHECK(text.find("first_pin = silver") != std::string::npos);
    CHECK(text.find("ten_thousand = silver") != std::string::npos);
    CHECK(text.find("mode_matches = bossrush:1") != std::string::npos);
    CHECK(text.find("rings_by_kind = shield:3, present:1") != std::string::npos);
    const Progress back = Progress::parse(config::IniDocument::parse(text));
    CHECK(back == p);
    CHECK(back.tier(Achievement::FirstPin) == Tier::Silver);
    CHECK_EQ(back.stats().firstSpindleDate, std::string("2026-12-17"));
    CHECK_EQ(back.stats().creditsWatched, std::uint64_t{1});
}

TEST_CASE(progress_an_older_progress_ini_still_loads) {
    // A 1.2.1 file: no 1.3 keys, no [Tiers].
    const char* old = "[Stats]\nmatches = 14\nneedles = 1200\nrounds_cleared = 40\nclose_calls = 3\nfires = 2\ncrowns = 1\nrings = 4\n"
                      "high_scores = 2\nspindles = 1\nbest_score = 9000\nbest_round = 12\nmodes_finished = battle, chaos\n\n"
                      "[Achievements]\nfirst_pin = 1\nround_10 = 1\nthousand_needles = 1\non_the_board = 1\n\n[Looks]\n\n[Gauntlet]\nbest = starter:3\n";
    const Progress p = Progress::parse(config::IniDocument::parse(old));
    CHECK_EQ(p.stats().needles, std::uint64_t{1200});
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Battle)], std::uint64_t{1}); // each mode it finished once
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Chaos)], std::uint64_t{1});
    CHECK_EQ(p.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Race)], std::uint64_t{0});
    CHECK_EQ(p.stats().needlesFired, std::uint64_t{0});
    CHECK(p.stats().firstMatchDate.empty());
    CHECK(p.tier(Achievement::FirstPin) == Tier::Bronze && p.tier(Achievement::ThousandNeedles) == Tier::Bronze);
    CHECK(p.tier(Achievement::Crowned) == Tier::None && !p.earned(Achievement::Goodbye));
    CHECK_EQ(p.gauntletBest("starter"), 3);
    // A 1.3 file with no mode matches yet keeps them at zero.
    const Progress fresh = Progress::parse(config::IniDocument::parse("[Stats]\nmodes_finished = battle\nmode_matches =\n"));
    CHECK_EQ(fresh.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Battle)], std::uint64_t{0});
}

TEST_CASE(progress_a_hand_edited_tier_needs_its_achievement) {
    const Progress forged = Progress::parse(config::IniDocument::parse("[Tiers]\nfirst_pin = platinum\n"));
    CHECK(forged.tier(Achievement::FirstPin) == Tier::None);
    const Progress odd = Progress::parse(config::IniDocument::parse("[Achievements]\nfirst_pin = 1\nround_10 = 1\n[Tiers]\nfirst_pin = diamond\nround_10 = gold\n"));
    CHECK(odd.tier(Achievement::FirstPin) == Tier::Bronze); // an unknown tier: just the achievement
    CHECK(odd.tier(Achievement::Round10) == Tier::Gold);
    const Progress junk = Progress::parse(config::IniDocument::parse(
        "[Stats]\nbest_rank = 42\nmode_matches = battle:x, nope:4, race:-2, crown:7\nrings_by_kind = shield:2, laser:9\nfirst_match_date = 2026-99-01\n"));
    CHECK_EQ(junk.stats().bestRank, 7);
    CHECK_EQ(junk.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Crown)], std::uint64_t{7});
    CHECK_EQ(junk.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Battle)], std::uint64_t{0});
    CHECK_EQ(junk.stats().modeMatches[gameplay::modeIndex(gameplay::ModeId::Race)], std::uint64_t{0});
    CHECK_EQ(junk.stats().ringsByKind[static_cast<std::size_t>(gameplay::PowerupKind::Shield)], std::uint64_t{2});
    CHECK(junk.stats().firstMatchDate.empty());
}

TEST_CASE(progress_merge_keeps_the_best_of_both_sides) {
    Progress a;
    a.addMatch(StationProgress{.mode = gameplay::ModeId::Battle, .needles = 900, .score = 5'000, .date = "2026-12-10"}, 5);
    a.countMatch(gameplay::ModeId::Battle, 60.0);
    a.noteGauntlet("starter", 4);
    a.recordDoor(3, 1'000, false);
    a.setLook(Look::Trails, true);
    Progress b;
    b.update(StationProgress{.ignitions = 3}); // hot hands: blue flames, on
    b.addMatch(StationProgress{.mode = gameplay::ModeId::Infinite, .needles = 300, .score = 12'000, .date = "2026-12-02"}, 9);
    for (int k = 0; k < 3; ++k) b.addCreditsWatched();
    b.noteGauntlet("starter", 2);
    b.noteGauntlet("finale", 6);
    b.recordDoor(3, 500, true);
    b.addPresents(12);
    a.merge(b);
    CHECK(a.earned(Achievement::HotHands) && a.earned(Achievement::Goodbye) && a.earned(Achievement::Unwrapped));
    CHECK(a.tier(Achievement::Goodbye) == Tier::Silver);
    CHECK(a.lookOn(Look::BlueFlames)); // newly unlocked here: the backup's choice comes along
    CHECK_EQ(a.stats().needles, std::uint64_t{900});
    CHECK_EQ(a.stats().bestScore, std::int64_t{12'000});
    CHECK_EQ(a.stats().bestRound, 0);
    CHECK_EQ(a.stats().creditsWatched, std::uint64_t{3});
    CHECK_EQ(a.stats().modesFinished,
             (1u << gameplay::modeIndex(gameplay::ModeId::Battle)) | (1u << gameplay::modeIndex(gameplay::ModeId::Infinite)));
    CHECK_EQ(a.stats().firstMatchDate, std::string("2026-12-02"));
    CHECK_EQ(a.gauntletBest("starter"), 4);
    CHECK_EQ(a.gauntletBest("finale"), 6);
    CHECK((a.door(3) == Progress::DoorResult{1'000, true}));
    CHECK_EQ(a.presentsOpened(), std::uint64_t{12});
    CHECK(a.takeTierUps().empty()); // an import queues no pop-ups
    // Merging is idempotent and a look this side already had keeps this side's choice.
    Progress again = a;
    again.merge(b);
    CHECK(again == a);
    Progress off;
    off.update(StationProgress{.ignitions = 3});
    off.setLook(Look::BlueFlames, false);
    off.merge(b);
    CHECK(!off.lookOn(Look::BlueFlames));
}

TEST_CASE(progress_a_cleared_boss_rush_unlocks_the_obsidian_needles_and_the_boss_slayer) {
    Progress p;
    CHECK(!p.unlocked(Look::BossSlayer));
    CHECK(!p.skinAvailable(render::NeedleSkin::Obsidian, false));
    p.setLook(Look::BossSlayer, true); // not yet: the switch does not stick
    CHECK(!p.lookOn(Look::BossSlayer));
    CHECK(p.addBossRushClear());  // the first clear unlocks
    CHECK(!p.addBossRushClear()); // later ones only count
    CHECK(p.unlocked(Look::BossSlayer));
    CHECK(p.skinAvailable(render::NeedleSkin::Obsidian, false));
    p.setLook(Look::BossSlayer, true);
    CHECK(p.lookOn(Look::BossSlayer));
    const Progress back = Progress::parse(config::IniDocument::parse(p.serialize()));
    CHECK_EQ(back.stats().bossRushClears, std::uint64_t{2});
    CHECK(back.lookOn(Look::BossSlayer));
    // A forged look without a clear stays off.
    const Progress forged = Progress::parse(config::IniDocument::parse("[Looks]\nboss_slayer = 1\n"));
    CHECK(!forged.lookOn(Look::BossSlayer));
    Progress merged;
    merged.merge(back);
    CHECK(merged.unlocked(Look::BossSlayer));
}
