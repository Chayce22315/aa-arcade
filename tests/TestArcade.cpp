// Cabinet flow: attract -> coin -> join -> match -> game over -> attract, with bots and humans.

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "Test.hpp"
#include "arcade/ArcadeMachine.hpp"
#include "collision/Collision.hpp"
#include "gameplay/Geometry.hpp"
#include "gameplay/LevelScript.hpp"

using namespace spindle;
using arcade::ArcadeInput;
using arcade::ArcadeMachine;
using arcade::ArcadeState;

namespace {

arcade::BotFactory factory() {
    return [](config::Difficulty d, std::uint64_t seed) -> std::unique_ptr<bots::BotController> {
        std::string err;
        auto brain = bots::BotBrain::create(bots::BotBrain::embeddedSource(), d, seed, &err);
        if (!brain) return nullptr;
        return std::make_unique<bots::BotController>(std::move(brain));
    };
}

config::Settings testSettings() {
    config::Settings s = config::Settings::defaults();
    s.gameplay.seed = 1234;
    s.arcade.voteSeconds = 10;
    s.arcade.gameOverTime = 3;
    s.gameplay.roundTimeLimit = 20;
    return s;
}

void ticks(ArcadeMachine& m, int n, ArcadeInput in = {}) {
    for (int i = 0; i < n; ++i) m.tick(in);
}

ArcadeInput startAt(int station) {
    ArcadeInput in;
    in.stations[static_cast<std::size_t>(station)].startPressed = true;
    return in;
}

ArcadeInput coin() {
    ArcadeInput in;
    in.coins = 1;
    return in;
}

constexpr int kSecond = gameplay::geom::kTickRate;

// Each listed (joined) station votes for the card under its cursor - battle, the first card - and the
// vote screen runs out: everyone voted, so 5 s, then the mode's card, then the match.
void voteBattleAndPlay(ArcadeMachine& m, std::initializer_list<int> voters) {
    for (int s : voters) m.tick(startAt(s));
    for (int i = 0; i < 20 * kSecond && m.state() == ArcadeState::Vote; ++i) m.tick({});
}

} // namespace

TEST_CASE(arcade_attract_cycles_pages_and_runs_a_bot_demo) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 1);
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.attractPage() == arcade::AttractPage::Title);
    ticks(m, static_cast<int>(ArcadeMachine::kTitleTime * kSecond) + 1);
    CHECK(m.attractPage() == arcade::AttractPage::HowTo);
    ticks(m, static_cast<int>(ArcadeMachine::kHowToTime * kSecond) + 1);
    CHECK(m.attractPage() == arcade::AttractPage::Demo);
    REQUIRE(m.match() != nullptr);
    CHECK_EQ(m.lineup().bots, 4);
    ticks(m, 5 * kSecond);
    int placed = 0;
    for (int s = 0; s < 4; ++s) placed += m.match()->field(s).placed() + (m.match()->participant(s)->totalPlaced);
    CHECK(placed > 0); // bots are actually playing
    ticks(m, static_cast<int>(ArcadeMachine::kDemoMaxTime * kSecond));
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.attractPage() != arcade::AttractPage::Demo);
}

TEST_CASE(arcade_start_without_credit_is_refused) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 1);
    m.tick(startAt(0));
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(m.needCoinFlash(0) > 0.0);
    bool refused = false;
    for (const auto& e : m.takeEvents()) refused |= e.type == arcade::ArcadeEventType::JoinRefused;
    CHECK(refused);
}

TEST_CASE(arcade_full_cycle_singleplayer_with_bots) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 3;
    s.bots.difficulty = config::Difficulty::Expert;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.tick(coin());
    CHECK(m.state() == ArcadeState::InsertCoin);
    CHECK_EQ(m.credits().credits(), 1);
    CHECK_EQ(m.bookkeeping().coins, std::uint64_t{1});
    m.tick(startAt(2));
    CHECK(m.state() == ArcadeState::Vote);
    CHECK_EQ(m.credits().credits(), 0);
    CHECK(m.joined()[2]);
    voteBattleAndPlay(m, {2});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.currentMode() == gameplay::ModeId::Battle);
    CHECK(m.lineup().mode == players::GameMode::Singleplayer);
    CHECK_EQ(m.lineup().humans, 1);
    CHECK_EQ(m.lineup().bots, 3);
    CHECK(m.lineup().seats[2] == players::SeatKind::Human);
    CHECK_EQ(m.bookkeeping().gamesSingleplayer, std::uint64_t{1});
    // The human never fires: each round costs a try; expert bots finish it off.
    ticks(m, 900 * kSecond);
    REQUIRE(m.state() != ArcadeState::Playing);
    REQUIRE(m.lastResult().has_value());
    CHECK(m.lastResult()->winner >= 0);
    CHECK(m.lastResult()->winner != 2);
    CHECK_EQ(m.bookkeeping().recentWinners.size(), std::size_t{1});
    CHECK_EQ(m.bookkeeping().botWins, std::uint64_t{1});
    ticks(m, (s.arcade.gameOverTime + 1) * kSecond);
    CHECK(m.state() == ArcadeState::Attract); // no credits left
}

TEST_CASE(arcade_multiplayer_join_and_early_start) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.multiplayerBots = 1;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.tick(coin());
    m.tick(coin());
    m.tick(startAt(0));
    m.tick(startAt(3));
    CHECK(m.joined()[0] && m.joined()[3]);
    m.tick(startAt(1)); // no credit left
    CHECK(!m.joined()[1]);
    CHECK(m.needCoinFlash(1) > 0.0);
    voteBattleAndPlay(m, {0, 3}); // both vote: the clock drops to 5 s
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.lineup().mode == players::GameMode::Multiplayer);
    CHECK_EQ(m.lineup().humans, 2);
    CHECK_EQ(m.lineup().bots, 1);
    CHECK(m.lineup().seats[1] == players::SeatKind::Bot);
    // Start presses during a match never add players.
    m.tick(startAt(2));
    CHECK(m.lineup().seats[2] == players::SeatKind::Empty);
    CHECK_EQ(m.bookkeeping().gamesMultiplayer, std::uint64_t{1});
}

TEST_CASE(arcade_free_play_and_coin_during_game_over_returns_to_press_start) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.arcade.freePlay = true;
    s.bots.singleplayerBots = 1;
    s.bots.difficulty = config::Difficulty::Expert;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.tick(startAt(1));
    CHECK(m.state() == ArcadeState::Vote);
    voteBattleAndPlay(m, {1});
    REQUIRE(m.state() == ArcadeState::Playing);
    for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) m.tick({});
    REQUIRE(m.state() == ArcadeState::GameOver);
    CHECK(m.rematchOpen()); // the results stay up while a rematch is offered
    ticks(m, static_cast<int>((std::max<double>(s.arcade.gameOverTime, ArcadeMachine::kRematchSeconds) + 1) * kSecond));
    CHECK(m.state() == ArcadeState::InsertCoin); // free play: straight back to "press start"
}

TEST_CASE(arcade_disconnect_pauses_and_start_resumes) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.arcade.freePlay = true;
    s.bots.singleplayerBots = 1;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    ticks(m, 3 * kSecond);
    m.stationDisconnected(0);
    CHECK(m.pausedForDisconnect());
    CHECK(m.match()->paused());
    const auto t = m.match()->tickCount();
    ticks(m, kSecond);
    CHECK_EQ(m.match()->tickCount(), t);
    m.tick(startAt(0)); // keyboard takes over
    CHECK(!m.pausedForDisconnect());
    ticks(m, 10);
    CHECK(m.match()->tickCount() > t);
    // A bot station losing a device does not pause.
    m.stationDisconnected(1);
    CHECK(!m.pausedForDisconnect());
    // continue mode never pauses.
    s.input.disconnectAction = config::DisconnectAction::Continue;
    m.applySettings(s);
    m.stationDisconnected(0);
    CHECK(!m.pausedForDisconnect());
}

TEST_CASE(arcade_service_menu_freezes_the_cabinet) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 1);
    m.setServiceOpen(true);
    m.tick(coin());
    CHECK_EQ(m.credits().credits(), 0);
    const double t = m.stateTime();
    ticks(m, kSecond);
    CHECK_EQ(m.stateTime(), t);
    m.setServiceOpen(false);
    m.tick(coin());
    CHECK_EQ(m.credits().credits(), 1);
}

// ------------------------------------------------------------------ high scores and initials

namespace {

// Fires when the needle would land well clear of every attached needle (as in TestMatch).
int aimed(const gameplay::Match& m, int s) {
    const gameplay::Playfield& f = m.field(s);
    if (!f.canFireAt(m.tickCount() + 1) || f.inFlight() > 0) return 0;
    const auto& c = f.config();
    const double flight = (c.launchDistance - c.needleLength) / c.needleSpeed;
    const auto& r = m.rotor().state();
    const double land = collision::wrapAngle(gameplay::geom::kAttachAngle - (r.angle + r.speed * (flight + gameplay::geom::kTickSeconds)));
    for (double a : f.attachedAngles())
        if (collision::angularDistance(land, a) < 2.5 * c.minSeparation) return 0;
    return 1;
}

int spamFire(const gameplay::Match& m, int s) { return m.field(s).canFireAt(m.tickCount() + 1) ? 1 : 0; }

// One tick with station `s` driven by `policy` while it is in the round.
void playTick(ArcadeMachine& m, int s, int (*policy)(const gameplay::Match&, int)) {
    ArcadeInput in;
    const gameplay::Match* match = m.match();
    if (m.state() == ArcadeState::Playing && match && match->phase() == gameplay::MatchPhase::Playing && match->stationInRound(s))
        in.stations[static_cast<std::size_t>(s)].firePresses = policy(*match, s);
    m.tick(in);
}

void press(ArcadeMachine& m, int s, arcade::StationButtons b) {
    ArcadeInput in;
    in.stations[static_cast<std::size_t>(s)] = b;
    m.tick(in);
}

std::vector<arcade::ArcadeEventType> eventTypes(ArcadeMachine& m) {
    std::vector<arcade::ArcadeEventType> out;
    for (const auto& e : m.takeEvents()) out.push_back(e.type);
    return out;
}

} // namespace

TEST_CASE(arcade_knocked_out_player_shoots_initials_while_the_match_goes_on) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.gameplay.tries = 2;
    s.gameplay.roundEndScreen = config::RoundEndScreen::Short;
    s.bots.singleplayerBots = 3;
    s.bots.difficulty = config::Difficulty::Expert;
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.setToday("2026-11-26");
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    // Round 1: aim properly and score.
    for (int i = 0; i < 60 * kSecond && m.match()->round() == 1; ++i) playTick(m, 0, aimed);
    REQUIRE(m.match()->participant(0)->score > 0);
    // Then crash every round until knocked out.
    for (int i = 0; i < 200 * kSecond && !m.match()->participant(0)->eliminated; ++i) playTick(m, 0, spamFire);
    REQUIRE(m.match()->participant(0)->eliminated);
    // The entry starts once that round's end screen is over.
    for (int i = 0; i < 10 * kSecond && !m.entry(0); ++i) m.tick({});
    REQUIRE(m.entry(0).has_value());
    CHECK(m.entering(0));
    m.takeEvents();
    // W / D (left / right) and fire: "AB", then back to "end".
    press(m, 0, {1, false, 0, 0, false, false}); // fire: A
    press(m, 0, {0, false, 0, 1, false, false}); // right
    press(m, 0, {1, false, 0, 0, false, false}); // fire: B
    press(m, 0, {0, false, 2, 0, false, false}); // left twice: wraps to "end"
    CHECK(m.entry(0)->cursor() == arcade::InitialsEntry::kEnd);
    press(m, 0, {1, false, 0, 0, false, false});
    CHECK(!m.entering(0));
    const auto types = eventTypes(m);
    CHECK(std::find(types.begin(), types.end(), arcade::ArcadeEventType::SaveHighScores) != types.end());
    const auto& rows = m.highScores().tables("battle").allTime.rows();
    REQUIRE(!rows.empty());
    CHECK_EQ(rows.front().name, std::string("AB"));
    CHECK_EQ(rows.front().score, m.match() ? m.match()->participant(0)->score : rows.front().score);
    CHECK_EQ(rows.front().date, std::string("2026-11-26"));
}

TEST_CASE(arcade_last_player_out_gets_the_initials_screen_before_the_results) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.gameplay.tries = 1;
    s.gameplay.roundEndScreen = config::RoundEndScreen::Off;
    s.bots.singleplayerBots = 0; // alone: the match ends when the player is out
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 1);
    m.tick(startAt(3));
    voteBattleAndPlay(m, {3});
    REQUIRE(m.state() == ArcadeState::Playing);
    for (int i = 0; i < 60 * kSecond && m.match()->round() == 1; ++i) playTick(m, 3, aimed);
    for (int i = 0; i < 120 * kSecond && m.state() == ArcadeState::Playing; ++i) playTick(m, 3, spamFire);
    REQUIRE(m.state() == ArcadeState::Initials);
    REQUIRE(m.entering(3));
    // Nobody types: the clock runs out and the station tag is saved, then the results follow.
    for (int i = 0; i < (s.arcade.initialsSeconds + 3) * kSecond && m.state() == ArcadeState::Initials; ++i) m.tick({});
    CHECK(m.state() == ArcadeState::GameOver);
    const auto& rows = m.highScores().tables("battle").allTime.rows();
    REQUIRE(rows.size() == 1);
    CHECK_EQ(rows[0].name, std::string("P4"));
    REQUIRE(m.lastResult().has_value());
    CHECK_EQ(m.lastResult()->scores[3], rows[0].score);
}

TEST_CASE(arcade_attract_shows_high_scores_once_there_are_any) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 1);
    arcade::HighScores h;
    h.finish(h.reserve("battle", 1234, 3, "P1"), "WREN");
    m.setHighScores(h);
    const int toDemoEnd = static_cast<int>((ArcadeMachine::kTitleTime + ArcadeMachine::kHowToTime + ArcadeMachine::kDemoMaxTime) * kSecond) + 3;
    bool sawPage = false;
    for (int i = 0; i < toDemoEnd + 2 * kSecond; ++i) {
        m.tick({});
        if (m.attractPage() == arcade::AttractPage::HighScores) sawPage = true;
    }
    CHECK(sawPage);
}

TEST_CASE(arcade_attract_shows_the_next_archive_card_each_loop) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 1);
    // No archives: the loop goes from the demo straight back to the title.
    const int loop = static_cast<int>((ArcadeMachine::kTitleTime + ArcadeMachine::kHowToTime + ArcadeMachine::kDemoMaxTime + ArcadeMachine::kArchiveTime) * kSecond);
    bool sawArchive = false;
    for (int i = 0; i < loop && !sawArchive; ++i) {
        m.tick({});
        sawArchive = m.attractPage() == arcade::AttractPage::Archive;
    }
    CHECK(!sawArchive);
    arcade::Archives a;
    a.history.push_back({"one", "2026-11-25", {"a"}});
    a.history.push_back({"two", "2026-11-26", {"b"}});
    m.setArchives(a);
    std::vector<std::size_t> cards;
    for (int i = 0; i < 3 * loop && cards.size() < 3; ++i) {
        const arcade::AttractPage before = m.attractPage();
        m.tick({});
        if (m.attractPage() == arcade::AttractPage::Archive && before != arcade::AttractPage::Archive) cards.push_back(m.archiveCardIndex());
    }
    REQUIRE(cards.size() == 3);
    CHECK_EQ(cards[0], std::size_t{0});
    CHECK_EQ(cards[1], std::size_t{1});
    CHECK_EQ(cards[2], std::size_t{2}); // the screen wraps it to the first card again
    ticks(m, static_cast<int>(ArcadeMachine::kArchiveTime * kSecond) + 1);
    CHECK(m.attractPage() == arcade::AttractPage::Title);
}

TEST_CASE(arcade_haptics_go_to_human_stations_only_and_never_the_demo) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 3;
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 7);
    // The attract demo is all bots: nothing buzzes.
    for (int i = 0; i < 40 * kSecond; ++i) {
        m.tick({});
        for (const auto& e : m.takeEvents()) CHECK(e.type != arcade::ArcadeEventType::Haptic);
    }
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    int ticksFelt = 0, others = 0;
    for (int i = 0; i < 40 * kSecond && m.match() && m.match()->round() == 1; ++i) {
        playTick(m, 0, aimed);
        for (const auto& e : m.takeEvents()) {
            if (e.type != arcade::ArcadeEventType::Haptic) continue;
            if (e.station != 0) ++others;
            if (e.haptic == arcade::HapticKind::Tick) ++ticksFelt;
        }
    }
    CHECK(ticksFelt > 0);
    CHECK_EQ(others, 0); // the three CPUs placed needles too, but never buzz
}

TEST_CASE(arcade_haptic_patterns_are_short_and_bounded) {
    using arcade::HapticKind;
    for (HapticKind k : {HapticKind::Tick, HapticKind::CloseCall, HapticKind::Fail, HapticKind::Fire, HapticKind::Clear, HapticKind::Digit,
                         HapticKind::Letter, HapticKind::Crown, HapticKind::Select}) {
        const auto p = arcade::hapticPattern(k);
        CHECK(p.strength > 0.0f && p.strength <= 1.0f);
        CHECK(p.milliseconds > 0 && p.milliseconds <= 250);
        CHECK(p.strength <= arcade::hapticPattern(HapticKind::Fail).strength);
    }
    CHECK(arcade::hapticPattern(HapticKind::Crown).doublePulse);
}

TEST_CASE(arcade_whats_new_shows_once_per_version_after_the_title) {
    gameplay::LevelScript levels;
    ArcadeMachine m(testSettings(), levels, factory(), {}, 3);
    m.setWhatsNew({"gold and ghost rings"}, "9.9.9");
    CHECK(m.whatsNewPending());
    ticks(m, static_cast<int>(ArcadeMachine::kTitleTime * kSecond) + 2);
    CHECK(m.attractPage() == arcade::AttractPage::WhatsNew);
    CHECK_EQ(m.bookkeeping().seenVersion, std::string("9.9.9"));
    CHECK(!m.whatsNewPending());
    bool saved = false;
    for (const auto& e : m.takeEvents()) saved |= e.type == arcade::ArcadeEventType::SaveBookkeeping;
    CHECK(saved);
    ticks(m, static_cast<int>(ArcadeMachine::kWhatsNewTime * kSecond) + 2);
    CHECK(m.attractPage() == arcade::AttractPage::HowTo);
    // Seen: the next loop goes straight from the title to how to play.
    arcade::Bookkeeping bk = arcade::Bookkeeping::parse(config::IniDocument::parse(m.bookkeeping().serialize()));
    CHECK_EQ(bk.seenVersion, std::string("9.9.9"));
    bk.clearCounters();
    CHECK_EQ(bk.seenVersion, std::string("9.9.9")); // clearing the counters does not bring the card back
    ArcadeMachine again(testSettings(), levels, factory(), bk, 3);
    again.setWhatsNew({"gold and ghost rings"}, "9.9.9");
    ticks(again, static_cast<int>(ArcadeMachine::kTitleTime * kSecond) + 2);
    CHECK(again.attractPage() == arcade::AttractPage::HowTo);
}

TEST_CASE(arcade_humans_earn_achievements_in_their_column_and_the_demo_never_does) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 3;
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 11);
    for (int i = 0; i < 40 * kSecond; ++i) m.tick({});
    CHECK_EQ(m.progress().earnedCount(), 0); // four CPUs played the demo
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    bool saved = false, toasted = false;
    for (int i = 0; i < 30 * kSecond && !m.progress().earned(arcade::Achievement::FirstPin); ++i) {
        playTick(m, 0, aimed);
        for (const auto& e : m.takeEvents()) saved |= e.type == arcade::ArcadeEventType::SaveProgress;
    }
    CHECK(m.progress().earned(arcade::Achievement::FirstPin));
    CHECK(saved);
    m.tick({});
    for (int st = 0; st < 4; ++st) {
        if (m.toast(st)) {
            CHECK_EQ(st, 0); // only the human's column shows it
            toasted = m.toast(st)->achievement == arcade::Achievement::FirstPin;
        }
    }
    CHECK(toasted);
}

TEST_CASE(arcade_music_is_calm_on_attract_and_builds_in_a_match) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 3;
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 5);
    m.tick({});
    CHECK(m.musicCue().scene == audio::MusicScene::Attract);
    m.tick(startAt(0));
    CHECK(m.musicCue().scene == audio::MusicScene::Match);
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    float lowest = 1.0f, highest = 0.0f;
    bool tally = false;
    for (int i = 0; i < 40 * kSecond && m.match()->round() == 1; ++i) {
        playTick(m, 0, aimed);
        if (m.match()->phase() == gameplay::MatchPhase::Playing) {
            lowest = std::min(lowest, m.musicCue().intensity);
            highest = std::max(highest, m.musicCue().intensity);
        }
        tally = tally || m.musicCue().scene == audio::MusicScene::Tally; // the round end plays the tally song
    }
    CHECK(lowest >= 0.4f);
    CHECK(highest > lowest); // the human's combo filled the meter a little
    CHECK(tally);
    CHECK(m.musicCue().scene == audio::MusicScene::Match || m.musicCue().scene == audio::MusicScene::Boss);
    CHECK(!m.musicCue().late); // match B waits for round kLateMusicRound
    m.setServiceOpen(true);
    CHECK(m.musicCue().scene == audio::MusicScene::Off);
    m.setServiceOpen(false);
    config::Settings quiet = s;
    quiet.audio.attractSound = false;
    m.applySettings(quiet);
    ArcadeMachine silent(quiet, levels, factory(), {}, 5);
    silent.tick({});
    CHECK(silent.musicCue().scene == audio::MusicScene::Off);
}

TEST_CASE(arcade_match_counts_in_ticks_up_and_flavours_its_music) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 3;
    s.arcade.freePlay = true;
    ArcadeMachine m(s, levels, factory(), {}, 9);
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.musicCue().flavor == audio::MusicFlavor::Normal); // battle
    std::vector<audio::SoundId> heard;
    for (int i = 0; i < 40 * kSecond && m.match() && m.match()->round() == 1; ++i) {
        playTick(m, 0, aimed);
        for (const auto& e : m.takeEvents())
            if (e.type == arcade::ArcadeEventType::Sound) heard.push_back(e.sound);
    }
    // 3, 2, 1, go - in that order, before the first needle sticks.
    const auto at = [&](audio::SoundId id) { return std::find(heard.begin(), heard.end(), id); };
    REQUIRE(at(audio::SoundId::CountGo) != heard.end());
    CHECK(at(audio::SoundId::Count3) < at(audio::SoundId::Count2));
    CHECK(at(audio::SoundId::Count2) < at(audio::SoundId::Count1));
    CHECK(at(audio::SoundId::Count1) < at(audio::SoundId::CountGo));
    // Needles tick on the climbing scale now (the old single hit is the service menu's).
    CHECK(at(audio::SoundId::NeedleHit) == heard.end());
    const bool ticked = std::any_of(heard.begin(), heard.end(), [](audio::SoundId id) {
        return static_cast<int>(id) >= static_cast<int>(audio::SoundId::Needle1) && static_cast<int>(id) <= static_cast<int>(audio::SoundId::Needle6);
    });
    CHECK(ticked);
    CHECK(arcade::musicFlavor(gameplay::ModeId::Blitz) == audio::MusicFlavor::Blitz);
    CHECK(arcade::musicFlavor(gameplay::ModeId::Chaos) == audio::MusicFlavor::Chaos);
    CHECK(arcade::musicFlavor(gameplay::ModeId::Daily) == audio::MusicFlavor::Daily);
    CHECK(arcade::musicFlavor(gameplay::ModeId::Marathon) == audio::MusicFlavor::Normal);
}

TEST_CASE(arcade_test_play_runs_one_level_alone_and_leaves_no_trace) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    ArcadeMachine m(s, levels, factory(), {}, 13);
    gameplay::LevelDef level;
    level.launchCount = 4;
    level.rotation.initialSpeed = 1.4;
    level.rotation.segments = {{1.4, 0.0, 30.0}};
    m.tick({});
    REQUIRE(m.state() == ArcadeState::Attract);
    REQUIRE(m.startTestPlay(level));
    CHECK(m.testPlaying());
    CHECK(m.state() == ArcadeState::Playing);
    CHECK(m.lineup().humans == 1 && m.lineup().bots == 0);
    CHECK(!m.startTestPlay(level)); // only from attract
    for (int i = 0; i < 60 * kSecond && m.testPlaying(); ++i) playTick(m, 0, aimed);
    CHECK(!m.testPlaying());
    CHECK(m.state() == ArcadeState::Attract);
    const auto r = m.takeTestPlayResult();
    REQUIRE(r.has_value());
    CHECK(r->cleared);
    CHECK_EQ(r->placed, 4);
    CHECK(!m.takeTestPlayResult().has_value()); // taken once
    // Nothing was counted: no games, no lifetime stats, no tables.
    CHECK_EQ(m.bookkeeping().gamesSingleplayer, std::uint64_t{0});
    CHECK_EQ(m.progress().stats().matches, std::uint64_t{0});
    CHECK(m.highScores().tables("gauntlet").allTime.empty());
    // Stopping a test play halfway reports it as stopped.
    REQUIRE(m.startTestPlay(level));
    ticks(m, kSecond);
    m.abortTestPlay();
    const auto stopped = m.takeTestPlayResult();
    REQUIRE(stopped.has_value());
    CHECK(stopped->aborted && !stopped->cleared);
    CHECK(m.state() == ArcadeState::Attract);
}

TEST_CASE(arcade_a_locked_theme_or_skin_is_drawn_classic_until_it_opens) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.appearance.theme = render::ThemeId::Festive;
    s.appearance.needleSkin = render::NeedleSkin::Gold;
    s.appearance.picked = true; // chosen looks (unpicked ones dress up for Christmas: TestEvents)
    ArcadeMachine m(s, levels, factory(), {}, 5);
    CHECK(m.theme() == render::ThemeId::Classic);
    CHECK(m.needleSkin() == render::NeedleSkin::Classic);
    m.setChristmasActive(true);
    CHECK(m.theme() == render::ThemeId::Festive);
    CHECK(m.needleSkin() == render::NeedleSkin::Classic); // gold needs six figures
    m.setChristmasActive(false);
    CHECK(m.theme() == render::ThemeId::Classic);
    m.progress().earn(arcade::Achievement::SnowedIn);
    CHECK(m.theme() == render::ThemeId::Festive); // kept for good
    // The pause menu's theme row: steps over available themes, plays the switch and asks for a save.
    m.takeEvents();
    CHECK(m.stepTheme(1) == render::ThemeId::Classic); // spindle is still locked
    CHECK(m.settings().appearance.theme == render::ThemeId::Classic);
    bool saved = false, sounded = false;
    for (const auto& e : m.takeEvents()) {
        saved |= e.type == arcade::ArcadeEventType::SaveAppearance;
        sounded |= e.type == arcade::ArcadeEventType::Sound && e.sound == audio::SoundId::ThemeSwitch;
    }
    CHECK(saved && sounded);
    CHECK(m.stepTheme(-1) == render::ThemeId::Festive);
}

// ------------------------------------------------------------------ 1.3: extras, rematch, ghost

namespace {

// Plays a free-play match at the given stations (they all vote battle) until its results are up.
void playToResults(ArcadeMachine& m, std::initializer_list<int> stations) {
    for (int s : stations) m.tick(startAt(s));
    voteBattleAndPlay(m, stations);
    for (int i = 0; i < 900 * kSecond && m.state() != ArcadeState::GameOver && m.state() != ArcadeState::Initials; ++i) m.tick({});
    for (int i = 0; i < 60 * kSecond && m.state() == ArcadeState::Initials; ++i) {
        ArcadeInput in;
        for (int s : stations) in.stations[static_cast<std::size_t>(s)].startPressed = i % 40 == 0; // shoot the default name
        m.tick(in);
    }
}

config::Settings freePlay(int bots) {
    config::Settings s = testSettings();
    s.arcade.freePlay = true;
    s.bots.singleplayerBots = bots;
    s.bots.difficulty = config::Difficulty::Expert;
    return s;
}

} // namespace

TEST_CASE(arcade_extra_game_waits_on_press_start_and_votes_its_one_card) {
    gameplay::LevelScript levels;
    ArcadeMachine m(freePlay(0), levels, factory(), {}, 1);
    CHECK(m.chooseExtra(ArcadeMachine::ExtraGame::of(gameplay::ModeId::Infinite)));
    CHECK(m.state() == ArcadeState::InsertCoin);
    REQUIRE(m.extraGame().has_value());
    m.tick(startAt(0));
    REQUIRE(m.state() == ArcadeState::Vote);
    REQUIRE(m.vote().modes().size() == 1);
    CHECK(m.vote().modes().front() == gameplay::ModeId::Infinite);
    m.tick(startAt(0)); // one card: pressing again starts
    for (int i = 0; i < 10 * kSecond && m.state() == ArcadeState::Vote; ++i) m.tick({});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.currentMode() == gameplay::ModeId::Infinite);
    CHECK_EQ(m.scoreTable(), std::string_view("infinite"));
    CHECK(m.match()->mode().bossEvery == gameplay::kInfiniteBossEvery);
    CHECK(!m.chooseExtra(ArcadeMachine::ExtraGame::of(gameplay::ModeId::BossRush))); // not in the middle of a game
    m.quitMatch();
    CHECK(m.state() == ArcadeState::Attract);
    CHECK(!m.extraGame().has_value()); // the attract loop drops it
    CHECK_EQ(m.voteModes().size(), m.enabledModes().size());
}

TEST_CASE(arcade_last_spin_plays_the_finale_pack_in_its_own_table) {
    gameplay::LevelScript levels;
    ArcadeMachine m(freePlay(0), levels, factory(), {}, 1);
    REQUIRE(m.finaleAvailable());
    CHECK_EQ(m.finalePack().levels.size(), std::size_t{10});
    CHECK(m.chooseExtra(ArcadeMachine::ExtraGame::lastSpin()));
    REQUIRE(m.extraGame().has_value());
    CHECK(m.extraGame()->mode == gameplay::ModeId::Gauntlet); // the finale is a gauntlet, whatever was asked
    m.tick(startAt(0));
    REQUIRE(m.state() == ArcadeState::Vote);
    m.tick(startAt(0));
    for (int i = 0; i < 10 * kSecond && m.state() == ArcadeState::Vote; ++i) m.tick({});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.currentMode() == gameplay::ModeId::Gauntlet);
    CHECK_EQ(m.scoreTable(), std::string_view("lastspin"));
    REQUIRE(m.match() != nullptr);
    CHECK_EQ(m.match()->mode().target, 10);
    m.quitMatch();
    // An ordinary gauntlet afterwards plays the gauntlet pack again, in the gauntlet's table.
    CHECK(!m.finalePlaying());
    CHECK_EQ(m.scoreTable(), std::string_view("gauntlet"));
}

TEST_CASE(arcade_rematch_replays_the_same_lineup_without_a_vote) {
    gameplay::LevelScript levels;
    config::Settings s = freePlay(1);
    ArcadeMachine m(s, levels, factory(), {}, 7);
    playToResults(m, {2});
    REQUIRE(m.state() == ArcadeState::GameOver);
    REQUIRE(m.rematchOpen());
    CHECK(m.rematchWanted(2));
    CHECK(!m.rematchWanted(0));
    CHECK(m.rematchTimeLeft() > 9.0);
    const players::Lineup before = m.lineup();
    m.tick(startAt(2));
    REQUIRE(m.state() == ArcadeState::Playing); // everyone who played is in: at once
    CHECK(m.currentMode() == gameplay::ModeId::Battle);
    CHECK(m.lineup().seats == before.seats);
    CHECK(m.lineup().bots == before.bots);
}

TEST_CASE(arcade_rematch_waits_for_everyone_then_goes_with_who_came_back) {
    gameplay::LevelScript levels;
    ArcadeMachine m(freePlay(0), levels, factory(), {}, 11);
    playToResults(m, {0, 1});
    REQUIRE(m.state() == ArcadeState::GameOver);
    REQUIRE(m.rematchOpen());
    m.tick(startAt(1));
    CHECK(m.state() == ArcadeState::GameOver); // still waiting for P1
    CHECK(m.rematchIn(1));
    CHECK(!m.rematchIn(0));
    for (int i = 0; i < 11 * kSecond && m.state() == ArcadeState::GameOver; ++i) m.tick({});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK_EQ(m.lineup().humans, 1);
    CHECK(m.lineup().seats[1] == players::SeatKind::Human);
}

TEST_CASE(arcade_rematch_costs_a_credit_and_a_newcomer_opens_a_vote_keeping_paid_seats) {
    gameplay::LevelScript levels;
    config::Settings s = testSettings();
    s.bots.singleplayerBots = 1;
    s.bots.difficulty = config::Difficulty::Expert;
    ArcadeMachine m(s, levels, factory(), {}, 3);
    m.tick(coin());
    playToResults(m, {0});
    REQUIRE(m.state() == ArcadeState::GameOver);
    REQUIRE(m.rematchOpen());
    m.tick(startAt(0)); // no credit left
    CHECK(m.state() == ArcadeState::GameOver);
    CHECK(!m.rematchIn(0));
    m.tick(coin());
    m.tick(coin());
    CHECK(m.rematchOpen());
    // A newcomer at station 3 opens a new game; nobody had paid for the rematch yet.
    m.tick(startAt(3));
    REQUIRE(m.state() == ArcadeState::Vote);
    CHECK(m.joined()[3]);
    CHECK(!m.joined()[0]);
}

TEST_CASE(arcade_ghost_races_the_record_game_in_a_free_column) {
    gameplay::LevelScript levels;
    config::Settings s = freePlay(0);
    ArcadeMachine m(s, levels, factory(), {}, 5);
    // A record game: two CPUs played battle; station 1 holds the record.
    gameplay::MatchConfig c = m.configFor(gameplay::ModeId::Battle);
    c.seed = 4242;
    const std::vector<gameplay::ParticipantSpec> specs{{0, gameplay::ParticipantKind::Bot}, {1, gameplay::ParticipantKind::Bot}};
    gameplay::Match rec(c, specs, levels);
    arcade::ReplayRecorder recorder;
    recorder.begin(rec.config(), specs, gameplay::ModeId::Battle, m.replayBuild());
    auto botA = factory()(config::Difficulty::Hard, 1), botB = factory()(config::Difficulty::Hard, 2);
    for (int i = 0; i < 40 * kSecond && !rec.over(); ++i) {
        std::array<int, gameplay::kMaxStations> fire{};
        if (rec.phase() == gameplay::MatchPhase::Playing) {
            if (rec.stationInRound(0)) fire[0] = botA->think(rec.rotor().state(), rec.field(0), rec.roundTime(), rec.roundTimeLeft(), rec.tickCount() + 1);
            if (rec.stationInRound(1)) fire[1] = botB->think(rec.rotor().state(), rec.field(1), rec.roundTime(), rec.roundTimeLeft(), rec.tickCount() + 1);
        }
        recorder.record(rec.tickCount(), fire);
        rec.tick(fire);
    }
    recorder.finish(rec);
    arcade::Replay r = recorder.replay();
    r.name = "ACE";
    r.station = 1;
    r.score = r.finalScores[1];
    REQUIRE(m.setReplay(r));

    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    REQUIRE(m.ghost() != nullptr);
    CHECK_EQ(m.ghostStation(), 1);
    CHECK_EQ(m.ghostColumn(), 1); // the first free column beside the player
    CHECK_EQ(m.ghostName(), std::string("ACE"));
    CHECK_EQ(m.match()->config().seed, 4242u); // the record's levels
    ticks(m, 20 * kSecond);
    CHECK(m.ghost()->tickCount() > 0);
    // In lockstep with the record: the ghost's state is the recorded match's at the same tick.
    gameplay::Match again(r.config, r.participants, levels);
    arcade::ReplayPlayer player(r);
    while (again.tickCount() < m.ghost()->tickCount()) again.tick(player.presses(again.tickCount()));
    CHECK_EQ(again.participant(1)->score + again.field(1).placed(), m.ghost()->participant(1)->score + m.ghost()->field(1).placed());

    // Other settings than the record's (a later start round): no ghost, the operator's settings stand.
    m.quitMatch();
    config::Settings later = s;
    later.gameplay.startRound = 5;
    m.applySettings(later);
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.ghost() == nullptr);
    CHECK_EQ(m.match()->config().startRound, 5);

    // Off: no ghost.
    m.quitMatch();
    s.arcade.ghost = false;
    m.applySettings(s);
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.ghost() == nullptr);
}

TEST_CASE(arcade_records_come_from_a_finished_match_and_take_the_initials) {
    gameplay::LevelScript levels;
    ArcadeMachine m(freePlay(1), levels, factory(), {}, 9);
    m.tick(startAt(0));
    voteBattleAndPlay(m, {0});
    REQUIRE(m.state() == ArcadeState::Playing);
    // P1 fires twice a second until the match is over: needles, a score, a few rounds.
    for (int i = 0; i < 600 * kSecond && m.state() == ArcadeState::Playing; ++i) {
        ArcadeInput in;
        in.stations[0].firePresses = i % (kSecond / 2) == 0 ? 1 : 0;
        m.tick(in);
    }
    REQUIRE((m.state() == ArcadeState::Initials || m.state() == ArcadeState::GameOver));
    const std::vector<arcade::RecordKind> kinds = m.newRecords(0);
    REQUIRE(!kinds.empty());
    CHECK(m.newRecords(1).empty()); // the CPU sets none
    const arcade::RecordEntry& survival = m.records().get(gameplay::ModeId::Battle, arcade::RecordKind::LongestSurvival);
    CHECK(survival.set && survival.value >= 1);
    bool saved = false;
    for (const auto& e : m.takeEvents()) saved |= e.type == arcade::ArcadeEventType::SaveRecords;
    CHECK(saved);
    // The initials shot for the high score name the records too.
    const bool entering = m.state() == ArcadeState::Initials;
    for (int i = 0; i < 60 * kSecond && m.state() == ArcadeState::Initials; ++i) {
        ArcadeInput in;
        in.stations[0].startPressed = i % 40 == 0;
        m.tick(in);
    }
    if (entering) {
        CHECK(!survival.name.empty());
        CHECK_EQ(survival.name, m.highScores().tables("battle").allTime.rows().front().name);
    }
}


TEST_CASE(arcade_custom_match_plays_the_preset_as_a_friendly) {
    gameplay::LevelScript levels;
    ArcadeMachine coins(testSettings(), levels, factory(), {}, 9);
    arcade::MatchPreset p;
    p.name = "slow and long";
    p.mode = gameplay::ModeId::Battle;
    p.tries = 2;
    p.roundSeconds = 90;
    p.startRound = 4;
    p.speed = 0.6;
    p.rings.clear();
    p.fireMeter = false;
    CHECK(!coins.chooseExtra(ArcadeMachine::ExtraGame::custom(p))); // free play only
    arcade::MatchPreset daily = p;
    daily.mode = gameplay::ModeId::Daily;
    ArcadeMachine m(freePlay(1), levels, factory(), {}, 9);
    CHECK(!m.chooseExtra(ArcadeMachine::ExtraGame::custom(daily)));
    REQUIRE(m.chooseExtra(ArcadeMachine::ExtraGame::custom(p)));
    CHECK(m.friendly());
    m.tick(startAt(0));
    REQUIRE(m.state() == ArcadeState::Vote);
    REQUIRE(m.vote().modes().size() == 1);
    m.tick(startAt(0));
    for (int i = 0; i < 10 * kSecond && m.state() == ArcadeState::Vote; ++i) m.tick({});
    REQUIRE(m.state() == ArcadeState::Playing);
    REQUIRE(m.match() != nullptr);
    const gameplay::MatchConfig& c = m.match()->config();
    CHECK_EQ(c.tries, 2);
    CHECK_EQ(c.startRound, 4);
    CHECK(c.powerups.empty());
    CHECK(!c.fireMeter);
    CHECK(std::abs(c.rotationScale - 0.6) < 1e-9);
    // Play it out: no table, no records, no achievements or stats.
    const auto statsBefore = m.progress().stats();
    for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) {
        ArcadeInput in;
        in.stations[0].firePresses = i % (kSecond / 2) == 0 ? 1 : 0;
        m.tick(in);
    }
    CHECK(m.state() == ArcadeState::GameOver); // no initials to shoot
    CHECK(m.newRecords(0).empty());
    CHECK(m.highScores().tables("battle").allTime.rows().empty());
    CHECK_EQ(m.progress().stats().matches, statsBefore.matches);
    for (const auto& e : m.takeEvents()) {
        CHECK(e.type != arcade::ArcadeEventType::SaveRecords);
        CHECK(e.type != arcade::ArcadeEventType::SaveReplay);
    }
    // A rematch is the same custom match.
    REQUIRE(m.rematchOpen());
    m.tick(startAt(0));
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.friendly());
    CHECK_EQ(m.match()->config().startRound, 4);
}

TEST_CASE(arcade_championship_plays_each_heat_and_crowns_a_champion) {
    gameplay::LevelScript levels;
    std::vector<arcade::Entrant> entrants;
    for (int i = 0; i < 5; ++i) { // two heats (3 and 2), then a final of two
        arcade::Entrant e;
        e.name = std::string(1, static_cast<char>('A' + i));
        e.skill = config::Difficulty::Expert;
        entrants.push_back(e);
    }
    ArcadeMachine coins(testSettings(), levels, factory(), {}, 3);
    CHECK(!coins.startChampionship(entrants, gameplay::ModeId::Battle, std::nullopt)); // free play only
    ArcadeMachine m(freePlay(0), levels, factory(), {}, 3);
    CHECK(!m.startChampionship(entrants, gameplay::ModeId::Teams, std::nullopt));
    REQUIRE(m.startChampionship(entrants, gameplay::ModeId::Battle, std::nullopt));
    bool saved = false;
    for (const auto& e : m.takeEvents()) saved |= e.type == arcade::ArcadeEventType::SaveChampionship;
    CHECK(saved);
    CHECK_EQ(m.championship().totalRounds(), 2);
    // A heat left from the pause menu is played again.
    REQUIRE(m.playChampionshipHeat());
    REQUIRE(m.state() == ArcadeState::Playing);
    CHECK(m.championshipPlaying());
    const arcade::Heat first = *m.championship().currentHeat();
    CHECK_EQ(m.lineup().bots, static_cast<int>(first.entrants.size()));
    CHECK_EQ(m.heatName(0), std::string_view(m.championship().entrants()[static_cast<std::size_t>(first.entrants[0])].name));
    CHECK_EQ(m.match()->config().seed, m.championship().heatSeed());
    m.quitMatch();
    CHECK(m.state() == ArcadeState::Attract);
    auto left = m.takeHeatEnded();
    REQUIRE(left.has_value());
    CHECK(!left->recorded);
    CHECK_EQ(m.championship().heatIndex(), 0);
    // Every heat played out by the CPUs.
    for (int heat = 0; heat < 3; ++heat) {
        REQUIRE(m.playChampionshipHeat());
        for (int i = 0; i < 900 * kSecond && m.state() == ArcadeState::Playing; ++i) m.tick({});
        REQUIRE(m.state() == ArcadeState::Attract);
        auto ended = m.takeHeatEnded();
        REQUIRE(ended.has_value());
        CHECK(ended->recorded);
        CHECK(ended->winner >= 0);
        CHECK(!ended->heat.empty());
    }
    REQUIRE(m.championship().finished());
    REQUIRE(m.championship().champion().has_value());
    CHECK(!m.playChampionshipHeat());
    // The archives remember the champion (records.ini), once.
    REQUIRE(m.records().champions().size() == 1);
    const arcade::ChampionEntry& champ = m.records().champions().front();
    CHECK_EQ(champ.name, m.championship().entrants()[static_cast<std::size_t>(*m.championship().champion())].name);
    CHECK(!champ.human);
    CHECK_EQ(champ.entrants, 5);
    CHECK(champ.mode == gameplay::ModeId::Battle);
    bool recordsSaved = false;
    for (const auto& e : m.takeEvents()) recordsSaved |= e.type == arcade::ArcadeEventType::SaveRecords;
    CHECK(recordsSaved);
    // Heats are the championship's own: nothing goes into the cabinet's tables.
    CHECK(m.highScores().tables("battle").allTime.rows().empty());
    m.abandonChampionship();
    CHECK(!m.championship().started());
}
