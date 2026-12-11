// Practice mode: the setup's pure helpers, and the arcade running practice without recording anything.

#include <algorithm>
#include <memory>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "arcade/Practice.hpp"
#include "gameplay/AimGuide.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"

using namespace spindle;
using arcade::ArcadeEventType;
using arcade::ArcadeInput;
using arcade::ArcadeMachine;
using arcade::ArcadeState;
using arcade::PracticeSetup;
using arcade::PracticeSource;
using arcade::PracticeStyle;

namespace {

constexpr int kSecond = gameplay::geom::kTickRate;

config::Settings practiceSettings() {
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 4321;
    s.gameplay.roundTimeLimit = 20;
    return s;
}

// Station 1's fire: always (soon touches), or only when the aim guide says the needle lands clear.
int spam(const gameplay::Match& m) { return m.field(0).canFireAt(m.tickCount() + 1) ? 1 : 0; }
int guided(const gameplay::Match& m) {
    const gameplay::Playfield& f = m.field(0);
    if (f.inFlight() > 0) return 0;
    const gameplay::ThrowPreview p = gameplay::previewThrow(f, m.rotor(), m.tickCount());
    return p.valid && !p.touches ? 1 : 0;
}

// Ticks with station 1 driven by policy; collects every event type the arcade sent.
void play(ArcadeMachine& m, int (*policy)(const gameplay::Match&), std::vector<ArcadeEventType>& seen) {
    ArcadeInput in;
    const gameplay::Match* match = m.match();
    if (m.state() == ArcadeState::Playing && match && match->phase() == gameplay::MatchPhase::Playing && match->stationInRound(0))
        in.stations[0].firePresses = policy(*match);
    m.tick(in);
    for (const auto& e : m.takeEvents()) seen.push_back(e.type);
}

bool saw(const std::vector<ArcadeEventType>& seen, ArcadeEventType t) { return std::find(seen.begin(), seen.end(), t) != seen.end(); }

} // namespace

TEST_CASE(practice_setup_is_clamped_and_bosses_snap_to_boss_rounds) {
    PracticeSetup s;
    s.round = 140;
    s.speedPercent = 10;
    s.rings = 99;
    PracticeSetup n = arcade::normalized(s, 0);
    CHECK_EQ(n.round, arcade::kPracticeMaxRound);
    CHECK_EQ(n.speedPercent, arcade::kPracticeMinSpeed);
    CHECK_EQ(n.rings, static_cast<int>(gameplay::kAllPowerups.size()));
    s = {};
    s.source = PracticeSource::Boss;
    s.round = 1;
    CHECK_EQ(arcade::normalized(s, 0).round, 10);
    s.round = 11;
    CHECK_EQ(arcade::normalized(s, 0).round, 20); // up to the next boss
    s.round = 99;
    CHECK_EQ(arcade::normalized(s, 0).round, 90);
    s = {};
    s.source = PracticeSource::Pack;
    s.round = 9;
    CHECK_EQ(arcade::normalized(s, 5).round, 5);
    s.round = 0;
    CHECK_EQ(arcade::normalized(s, 5).round, 1);
}

TEST_CASE(practice_round_steps_by_source) {
    PracticeSetup s;
    s.round = 1;
    CHECK_EQ(arcade::practiceRound(s, -1, 0), 1);
    CHECK_EQ(arcade::practiceRound(s, 1, 0), 2);
    s.round = arcade::kPracticeMaxRound;
    CHECK_EQ(arcade::practiceRound(s, 1, 0), arcade::kPracticeMaxRound);
    s.source = PracticeSource::Boss;
    s.round = 30;
    CHECK_EQ(arcade::practiceRound(s, 1, 0), 40);
    CHECK_EQ(arcade::practiceRound(s, -1, 0), 20);
    s.round = 10;
    CHECK_EQ(arcade::practiceRound(s, -1, 0), 10);
    s.source = PracticeSource::Pack;
    s.round = 3;
    CHECK_EQ(arcade::practiceRound(s, 1, 3), 3);
    CHECK_EQ(arcade::practiceRound(s, -2, 3), 1);
}

TEST_CASE(practice_drill_config_is_one_round_with_one_try) {
    gameplay::MatchConfig base;
    base.rotationScale = 1.2;
    base.readyDelay = 2.0;
    base.powerups = {gameplay::PowerupKind::Shield, gameplay::PowerupKind::Gold};
    PracticeSetup s;
    s.round = 17;
    s.speedPercent = 50;
    const gameplay::MatchConfig c = arcade::practiceConfig(s, base, 0);
    CHECK(c.mode.id == gameplay::ModeId::Battle);
    CHECK(c.mode.end == gameplay::MatchEnd::Stages);
    CHECK_EQ(c.mode.target, 1);
    CHECK_EQ(c.tries, 1);
    CHECK_EQ(c.startRound, 17);
    CHECK(c.tally == gameplay::scoring::TallyStyle::Off);
    CHECK(std::fabs(c.rotationScale - 0.6) < 1e-9);
    CHECK(c.readyDelay <= arcade::kPracticeReadyDelay);
    CHECK(c.powerups == base.powerups); // rings as the game plays them
    s.rings = -1;
    CHECK(arcade::practiceConfig(s, base, 0).powerups.empty());
    s.rings = 2;
    const auto only = arcade::practiceConfig(s, base, 0).powerups;
    REQUIRE(only.size() == 1);
    CHECK(only[0] == gameplay::kAllPowerups[1]);
}

TEST_CASE(practice_run_config_plays_on_with_three_tries) {
    gameplay::MatchConfig base;
    PracticeSetup s;
    s.style = PracticeStyle::Run;
    s.round = 5;
    gameplay::MatchConfig c = arcade::practiceConfig(s, base, 0);
    CHECK(c.mode == gameplay::modeRules(gameplay::ModeId::Battle));
    CHECK_EQ(c.tries, arcade::kPracticeRunTries);
    CHECK_EQ(c.startRound, 5);
    s.source = PracticeSource::Pack;
    s.round = 4;
    c = arcade::practiceConfig(s, base, 10);
    CHECK(c.mode.id == gameplay::ModeId::Gauntlet);
    CHECK_EQ(c.mode.target, 7); // stages 4..10
    CHECK_EQ(c.startRound, 4);
}

TEST_CASE(practice_stats_track_clears_streaks_and_best_time) {
    arcade::PracticeStats st;
    CHECK_EQ(st.clearRate(), 0);
    st.cleared(4.0);
    st.cleared(3.5);
    st.missed();
    st.cleared(5.0);
    CHECK_EQ(st.clears, 3);
    CHECK_EQ(st.misses, 1);
    CHECK_EQ(st.streak, 1);
    CHECK_EQ(st.bestStreak, 2);
    CHECK(st.bestClear == 3.5);
    CHECK(st.lastClear == 5.0);
    CHECK_EQ(st.clearRate(), 75);
    CHECK_EQ(arcade::practiceRingsName(-1), std::string("none"));
    CHECK_EQ(arcade::practiceRingsName(1), std::string("shield only"));
    PracticeSetup boss;
    boss.source = PracticeSource::Boss;
    boss.round = 30;
    CHECK_EQ(arcade::practiceRoundName(boss), std::string("boss 3 (round 30)"));
}

TEST_CASE(arcade_practice_drill_retries_a_miss_moves_on_after_a_clear_and_records_nothing) {
    gameplay::LevelScript levels;
    ArcadeMachine m(practiceSettings(), levels, nullptr, {}, 5);
    m.tick({});
    PracticeSetup s;
    s.round = 3;
    REQUIRE(m.startPractice(s));
    CHECK(m.practicing());
    CHECK(!m.startPractice(s)); // only from attract
    CHECK(m.state() == ArcadeState::Playing);
    CHECK_EQ(m.lineup().humans, 1);
    std::vector<ArcadeEventType> seen;
    // Throwing as fast as possible soon touches: the same round again.
    for (int i = 0; i < 30 * kSecond && m.practiceRoundStats().misses == 0; ++i) play(m, spam, seen);
    REQUIRE(m.practiceRoundStats().misses == 1);
    for (int i = 0; i < 4 * kSecond && m.match()->phase() != gameplay::MatchPhase::Playing; ++i) play(m, guided, seen);
    CHECK(m.practicing());
    CHECK_EQ(m.practice().round, 3);
    CHECK_EQ(m.practiceRoundStats().attempts, 2);
    CHECK(m.practiceRoundStats().throws > 0);
    // Throwing only where the aim guide shows clear: a clear, then round 4.
    for (int i = 0; i < 60 * kSecond && m.practice().round == 3; ++i) play(m, guided, seen);
    CHECK_EQ(m.practice().round, 4);
    CHECK_EQ(m.practiceSessionStats().clears, 1);
    CHECK(m.practiceSessionStats().bestClear > 0.0);
    CHECK_EQ(m.practiceRoundStats().attempts, 0); // a new round, new numbers
    // Nothing was recorded anywhere, and no match ever started or ended as far as the platform knows.
    CHECK(!saw(seen, ArcadeEventType::MatchStarted));
    CHECK(!saw(seen, ArcadeEventType::MatchEnded));
    CHECK(!saw(seen, ArcadeEventType::SaveProgress));
    CHECK(!saw(seen, ArcadeEventType::SaveHighScores));
    CHECK(!saw(seen, ArcadeEventType::SaveReplay));
    CHECK_EQ(m.bookkeeping().gamesSingleplayer, std::uint64_t{0});
    CHECK_EQ(m.bookkeeping().playSeconds, std::uint64_t{0});
    CHECK_EQ(m.progress().stats().matches, std::uint64_t{0});
    CHECK(m.progress() == arcade::Progress{}); // no achievements, no lifetime numbers
    CHECK(m.highScores().tables("battle").allTime.empty());
}

TEST_CASE(arcade_practice_run_ends_back_at_the_setup) {
    gameplay::LevelScript levels;
    ArcadeMachine m(practiceSettings(), levels, nullptr, {}, 6);
    m.tick({});
    PracticeSetup s;
    s.style = PracticeStyle::Run;
    s.round = 2;
    REQUIRE(m.startPractice(s));
    std::vector<ArcadeEventType> seen;
    for (int i = 0; i < 200 * kSecond && m.practicing(); ++i) play(m, spam, seen);
    CHECK(!m.practicing());
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.takePracticeEnded());
    CHECK(!m.takePracticeEnded()); // once
    CHECK_EQ(m.practiceSessionStats().misses, arcade::kPracticeRunTries);
    CHECK(!saw(seen, ArcadeEventType::MatchEnded));
    CHECK(!saw(seen, ArcadeEventType::SaveProgress));
}

TEST_CASE(arcade_practice_steps_rounds_and_slows_down) {
    gameplay::LevelScript levels;
    ArcadeMachine m(practiceSettings(), levels, nullptr, {}, 7);
    m.tick({});
    PracticeSetup s;
    s.source = PracticeSource::Boss;
    s.round = 10;
    REQUIRE(m.startPractice(s));
    CHECK(m.practiceStep(1));
    CHECK_EQ(m.practice().round, 20);
    CHECK(!m.practiceStep(-5) || m.practice().round == 10);
    CHECK_EQ(m.practice().round, 10);
    CHECK(!m.practiceStep(-1)); // already the first boss
    for (int i = 0; i < 2 * kSecond; ++i) m.tick({});
    REQUIRE(m.match()->phase() == gameplay::MatchPhase::Playing);
    CHECK(m.match()->bossRound());
    const std::uint64_t before = m.match()->tickCount();
    m.setPracticeOptions(true, true);
    for (int i = 0; i < kSecond; ++i) m.tick({});
    CHECK_EQ(m.match()->tickCount() - before, std::uint64_t{kSecond / arcade::kPracticeSlowEvery});
    // A press during a skipped tick waits for the next one the match plays.
    const int left = m.match()->field(0).needlesLeft();
    ArcadeInput fire;
    fire.stations[0].firePresses = 1;
    m.tick(fire);
    m.tick({});
    CHECK_EQ(m.match()->field(0).needlesLeft(), left - 1);
    m.quitMatch();
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.takePracticeEnded());
}

TEST_CASE(arcade_practice_from_a_pack_plays_its_stages) {
    gameplay::LevelScript levels;
    ArcadeMachine m(practiceSettings(), levels, nullptr, {}, 8);
    m.tick({});
    gameplay::LevelPack pack;
    pack.name = "two";
    for (int i = 0; i < 2; ++i) {
        gameplay::LevelDef d;
        d.launchCount = 3 + i;
        d.rotation.initialSpeed = 1.0;
        d.rotation.segments = {{1.0, 0.0, 30.0}};
        pack.levels.push_back(d);
    }
    PracticeSetup s;
    s.source = PracticeSource::Pack;
    s.round = 2;
    CHECK(!m.startPractice(s)); // a pack source needs the pack
    REQUIRE(m.startPractice(s, pack));
    CHECK_EQ(m.practiceStages(), 2);
    CHECK(m.currentMode() == gameplay::ModeId::Gauntlet);
    for (int i = 0; i < 2 * kSecond; ++i) m.tick({});
    CHECK_EQ(m.match()->field(0).needlesLeft(), 4);
}
